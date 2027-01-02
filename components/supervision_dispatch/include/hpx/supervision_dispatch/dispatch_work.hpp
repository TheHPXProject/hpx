//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/supervision_dispatch/dispatch_work.hpp
/// \page hpx::supervision::dispatch_work, hpx::supervision::invoke_fenced_action
/// \headerfile hpx/supervision_dispatch.hpp

/// \brief Fenced action dispatch for the supervision subsystem.
///
/// This header provides the machinery to dispatch an HPX action to a target
/// component while enforcing supervision "fencing" semantics: once a target has
/// latched a terminal event for a given epoch, no further actions for that
/// epoch may execute against it. Dispatch performs a cheap, non-authoritative
/// admission check on the caller's locality and an authoritative re-check on
/// the target's own locality (via hpx::colocated), immediately before invoking
/// the wrapped action, closing the race between admission and invocation.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_colocated.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>

#include <hpx/supervision_dispatch/discovery.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>
#include <utility>

#include <hpx/config/warnings_prefix.hpp>

/// \namespace hpx::supervision
///
/// Types and functions implementing HPX's supervision and fenced dispatch
/// facilities.
namespace hpx::supervision {

    // invoke_fenced_action() sends a call after a component that migrated
    template <typename Action, typename IdType, typename Epoch, typename... Ts>
    struct fenced_action;

    namespace detail {

        // Throws target_fenced if this locality, the target's, doesn't admit
        // calls for epoch anymore: it latched a terminal event for it, or
        // moved on to a newer one. This check is authoritative: it runs on
        // the locality that owns the target's supervision_manager state.
        template <typename Epoch>
        void throw_if_fenced(Epoch const epoch)
        {
            if (hpx::supervision::check_admission(hpx::find_here(), epoch) ==
                dispatch_outcome::rejected_fenced)
            {
                // Target latched a terminal event for this epoch, or moved
                // on to a newer one, without the client's own
                // (non-authoritative) check_admission() having seen it.
                // Surface this as an exceptional future so callers can
                // distinguish "fenced" dispatch failures from other errors.
                HPX_THROW_EXCEPTION_MODE(hpx::error::target_fenced,
                    hpx::throwmode::lightweight,
                    "hpx::supervision::invoke_fenced_action",
                    "target has latched a terminal event for this epoch or "
                    "has moved on to a newer epoch; dispatch was fenced and "
                    "the wrapped action was not invoked");
            }
        }

        // Where a component that can migrate lives, and a pin that keeps it
        // there if that is this locality: it must stay here from the
        // admission check until the wrapped action has run, otherwise the
        // action would follow it to a locality that never checked the epoch.
        // The thread running invoke_fenced_action() doesn't pin it:
        // hpx::colocated sent the call to the locality, not to the
        // component. The pin is empty if the component left this locality
        // after hpx::colocated resolved it here, or is leaving.
        template <typename Component, typename IdType>
        std::pair<naming::address, components::pinned_ptr> pin_if_here(
            IdType const& target)
        {
            // Find out whether the component lives here. resolve() takes the
            // address from the cache if it is there and the object isn't
            // known to have migrated; otherwise it asks the locality managing
            // its id, which also waits for a migration in progress. (A
            // locality the component migrated to may not have its address
            // cached. Sending the call after the component without knowing
            // it isn't here could send it back here.)
            naming::address addr = agas::resolve(hpx::launch::sync, target);
            if (naming::get_locality_id_from_gid(addr.locality_) !=
                agas::get_locality_id())
            {
                return {HPX_MOVE(addr), components::pinned_ptr()};
            }

            // AGAS checks under its lock that the component still lives at
            // this address and isn't being migrated, and only then pins it.
            // A pin fails without the component being reported as migrated
            // if its migration has started already: it is leaving, so it
            // counts as gone.
            auto const lva = addr.address_;
            auto [migrated, pinned] =
                agas::was_object_migrated(target.get_gid(), lva, [lva] {
                    return components::pinned_ptr::create<Component>(lva);
                });
            if (migrated)
            {
                pinned = components::pinned_ptr();
            }
            return {HPX_MOVE(addr), HPX_MOVE(pinned)};
        }

        // Runs call() through the decorations of Action's component type,
        // the way the component's actions are run (see
        // basic_action::construct_thread_function()), e.g. under the lock of
        // locking_hook. (migration_support's pins the component once more.)
        // Decorations apply to a thread function: call is wrapped in one,
        // and its result handed out.
        template <typename Action, typename F>
        typename Action::local_result_type run_decorated(
            naming::address_type const lva, F& call)
        {
            using result_type = typename Action::local_result_type;
            using decorate = traits::action_decorate_function<Action>;

            // (nothing to hold for a void result)
            std::optional<std::conditional_t<std::is_void_v<result_type>,
                hpx::util::unused_type, result_type>>
                result;
            decorate::call(lva, [&](threads::thread_restart_state) {
                if constexpr (std::is_void_v<result_type>)
                {
                    call();
                }
                else
                {
                    result.emplace(call());
                }
                return threads::thread_result_type{
                    threads::thread_schedule_state::terminated,
                    threads::invalid_thread_id};
            })(threads::thread_restart_state::signaled);

            if constexpr (!std::is_void_v<result_type>)
            {
                return HPX_MOVE(*result);
            }
        }

        // Calls the pinned component at addr directly, as hpx::sync does for
        // a local component. hpx::sync would look the component up again: if
        // its migration was requested after it was pinned, AGAS already
        // reports it as migrated, so hpx::sync would send the call after it
        // and wait for the migration, which waits for this pin to be
        // released: a deadlock.
        //
        // The call owns the pin and the arguments. It may run on another
        // thread (see below), and the wait for it can end before it is done:
        // the runtime aborts suspended threads when it stops, or the waiting
        // thread is interrupted. The component stays pinned and the
        // arguments alive until the call returns. A future or client result
        // retains the pin until its shared state becomes ready.
        template <typename Action, typename Epoch, typename... Ts>
        typename Action::local_result_type invoke_pinned(Epoch const epoch,
            naming::address addr, components::pinned_ptr pinned, Ts... ts)
        {
            using result_type = typename Action::local_result_type;
            using remote_result_type = typename Action::remote_result_type;

            auto call = [epoch, addr, pinned = HPX_MOVE(pinned),
                            args = hpx::make_tuple(
                                HPX_MOVE(ts)...)]() mutable -> result_type {
                // Check admission again right before the call: it may run on
                // another thread, or wait for a lock of the component (see
                // run_decorated()), after the caller's check, and the target
                // may have latched a terminal event meanwhile.
                throw_if_fenced(epoch);

                return hpx::invoke_fused(
                    [&](auto&&... vs) -> result_type {
                        if constexpr (std::is_void_v<result_type>)
                        {
                            Action::execute_function(addr.address_, addr.type_,
                                HPX_FORWARD(decltype(vs), vs)...);
                        }
                        else if constexpr (traits::is_future_v<result_type> ||
                            traits::is_client_v<result_type>)
                        {
                            auto result = traits::get_remote_result<result_type,
                                remote_result_type>::call(Action::
                                    execute_function(addr.address_, addr.type_,
                                        HPX_FORWARD(decltype(vs), vs)...));
                            if (result.valid())
                            {
                                traits::detail::get_shared_state(result)
                                    ->set_on_completed(
                                        [pin = HPX_MOVE(pinned)]() mutable {
                                            pin = {};
                                        });
                            }
                            return result;
                        }
                        else
                        {
                            return traits::get_remote_result<result_type,
                                remote_result_type>::call(Action::
                                    execute_function(addr.address_, addr.type_,
                                        HPX_FORWARD(decltype(vs), vs)...));
                        }
                    },
                    HPX_MOVE(args));
            };

            // The action may ask for a larger stack than this thread has
            // (hpx::sync checks the same, see can_invoke_locally()): run it
            // on a thread with that stack then, and wait for it. Running the
            // decorated call on this thread is fine: it runs fenced_action, a
            // plain action without decorations of its own.
            constexpr threads::thread_stacksize stacksize =
                traits::action_stacksize_v<Action>;
            std::ptrdiff_t const requested = threads::get_stack_size(stacksize);
            if (this_thread::get_stack_size() >= requested &&
                this_thread::has_sufficient_stack_space(requested))
            {
                return run_decorated<Action>(addr.address_, call);
            }
            return hpx::async(hpx::launch::async_policy(
                                  traits::action_priority_v<Action>, stacksize),
                [lva = addr.address_, call = HPX_MOVE(call)]() mutable {
                    return run_decorated<Action>(lva, call);
                })
                .get();
        }
    }    // namespace detail

    /// \brief Remote dispatch point that performs the authoritative admission
    ///        re-check and invokes the wrapped action.
    ///
    /// This is the function body that actually runs as the action on the
    /// *destination* locality (the target's own locality, reached via
    /// hpx::colocated in dispatch_work()). It is invoked by fenced_action once
    /// the action has been dispatched.
    ///
    /// The admission check performed here runs on the same locality/thread that
    /// owns the target's supervision_manager state, so there is no suspension
    /// point between this check and the actual invocation below. This is what
    /// closes the client-side/dispatch race: even if the client's own
    /// (non-authoritative) check_admission() in dispatch_work() returned
    /// `admitted`, the target may have latched a terminal event for this epoch,
    /// or moved on to a newer one, in the meantime, and this re-check will
    /// catch it.
    ///
    /// This re-check is authoritative only because a joining registry (see
    /// components/supervision_dispatch/src/server/registry_server.cpp)
    /// dual-publishes lifecycle mirrors for a joined peer onto that peer's own
    /// locality, in addition to the joining registry's local copy: \p target
    /// must resolve to that same peer locality for this guarantee to hold.
    /// Dispatching \p target against an unrelated third locality - one that
    /// never received the dual-published mirror for this target - remains
    /// out of contract; the re-check performed there consults a
    /// supervision_manager state that was never seeded for \p target and so
    /// cannot detect fencing.
    ///
    /// \tparam Action  The wrapped HPX action type to invoke on admission.
    /// \tparam IdType  Type of the target identifier forwarded to \p act (this
    ///                 type is always `hpx::id_type`).
    /// \tparam Epoch   Type of the fencing epoch value (this type is always
    ///                 `std::uint64_t`).
    /// \tparam Ts      Types of the additional arguments forwarded to \p act.
    ///
    /// \param act    The action instance to invoke once admission succeeds.
    /// \param target Identifier of the component instance being dispatched
    ///               to; forwarded to \p act (the epoch is fencing metadata
    ///               only and is not part of \p act's argument list).
    /// \param epoch  The fencing epoch to check admission for.
    /// \param ts     Additional arguments forwarded to \p act.
    ///
    /// \return The result of invoking \p act, obtained via hpx::sync (run
    ///         directly/locally, without an extra parcel hop, since this
    ///         function already executes on the target's locality).
    ///
    /// \throws hpx::exception with hpx::error::target_fenced if the target has
    ///         latched a terminal event for \p epoch, or has moved on to a
    ///         newer epoch, in which case the wrapped action is not invoked.
    template <typename Action, typename IdType, typename Epoch, typename... Ts>
    hpx::traits::extract_action_t<Action>::local_result_type
    invoke_fenced_action(Action act, IdType target, Epoch const epoch, Ts... ts)
    {
        // The result type is spelled out rather than deduced: fenced_action
        // derives from an action made from this function's type, and this
        // body names fenced_action, so the type must be known without
        // instantiating the body.
        using action_type = hpx::traits::extract_action_t<Action>;
        using component_type = typename action_type::component_type;

        // A component that can migrate is pinned here until the wrapped
        // action has run, see detail::pin_if_here().
        if constexpr (traits::component_supports_migration<
                          component_type>::call())
        {
            if (naming::detail::is_migratable(target.get_gid()))
            {
                auto [addr, pinned] =
                    detail::pin_if_here<component_type>(target);
                if (!pinned)
                {
                    // The component isn't here (anymore): send the fenced
                    // call after it, so the locality it lives on now makes
                    // the check.
                    return hpx::detail::async_colocated_impl<
                        fenced_action<Action, IdType, Epoch, Ts...>, false>(
                        target, act, target, epoch, HPX_MOVE(ts)...)
                        .get();
                }

                detail::throw_if_fenced(epoch);
                return detail::invoke_pinned<action_type>(
                    epoch, HPX_MOVE(addr), HPX_MOVE(pinned), HPX_MOVE(ts)...);
            }
        }

        // Authoritative re-check: runs on the same locality/thread that owns
        // the target's supervision_manager state, so there is no suspension
        // point between this check and the actual invocation below -- this is
        // what closes the client-side/dispatch race.
        detail::throw_if_fenced(epoch);

        // Admitted: forward straight into the wrapped Action. Note only
        // `target` (not `epoch`) is passed on -- epoch is fencing metadata
        // consumed entirely by this wrapper, not part of Action's own
        // argument list. hpx::sync runs the action body directly/locally
        // (no extra parcel hop) since we're already on target's locality.
        return hpx::sync(act, HPX_MOVE(target), HPX_MOVE(ts)...);
    }

    /// \brief HPX action wrapper for invoke_fenced_action().
    ///
    /// Registers invoke_fenced_action<Action, IdType, Epoch, Ts...> as an HPX
    /// action so it can be dispatched with \c hpx::async/\c hpx::colocated (see
    /// dispatch_work()).
    ///
    /// \tparam Action  The wrapped HPX action type.
    /// \tparam IdType  Type of the target identifier.
    /// \tparam Epoch   Type of the fencing epoch value.
    /// \tparam Ts      Types of the additional action arguments.
    template <typename Action, typename IdType, typename Epoch, typename... Ts>
    struct fenced_action
      : hpx::actions::make_action_t<
            decltype(&invoke_fenced_action<Action, IdType, Epoch, Ts...>),
            &invoke_fenced_action<Action, IdType, Epoch, Ts...>,
            fenced_action<Action, IdType, Epoch, Ts...>>
    {
    };

    namespace detail {

        template <typename Action,
            typename Args = typename Action::arguments_type>
        struct fenced_action_pack;

        template <typename Action, typename... Args>
        struct fenced_action_pack<Action, hpx::tuple<Args...>>
        {
            using type =
                fenced_action<Action, hpx::id_type, std::uint64_t, Args...>;
        };
    }    // namespace detail

    /// \brief Type trait that derives the fenced-action wrapper type for a
    ///        given HPX \p Action.
    ///
    /// Given an existing HPX action type \p Action, this trait computes the
    /// corresponding fenced_action specialization that wraps it: the target
    /// identifier type is fixed to `hpx::id_type`, the fencing epoch type is
    /// fixed to `std::uint64_t`, and the remaining argument types are taken
    /// from \c Action::arguments_type (i.e. \p Action's own declared argument
    /// list, unpacked via detail::fenced_action_pack).
    ///
    /// This is the type-level building block used by dispatch_work() to obtain
    /// the concrete fenced_action type to instantiate/register for a given
    /// wrapped action, without requiring callers to spell out fenced_action's
    /// template arguments by hand.
    ///
    /// \tparam Action The wrapped HPX action type whose fenced dispatch
    ///                wrapper should be derived.
    ///
    /// \see fenced_action
    /// \see detail::fenced_action_pack
    /// \see make_fenced_action_t
    template <typename Action>
        requires(hpx::traits::is_action_v<Action>)
    struct make_fenced_action
    {
        using type = detail::fenced_action_pack<Action>::type;
    };

    /// \brief Convenience alias for \c make_fenced_action<Action>::type.
    ///
    /// Yields the fenced_action wrapper type for \p Action directly, avoiding
    /// nested-type boilerplate at call sites.
    ///
    /// \tparam Action The wrapped HPX action type whose fenced dispatch
    ///                wrapper should be derived.
    ///
    /// \see make_fenced_action
    template <typename Action>
    using make_fenced_action_t = make_fenced_action<Action>::type;

    /// \brief Dispatch an action to \p target under supervision fencing, by
    ///        action type template argument.
    ///
    /// This is the local dispatch point invoked by callers; it runs on the
    /// *caller's* locality. It first performs a cheap, non-authoritative
    /// admission check to avoid a wasted round trip when the caller's local
    /// view already shows the target fenced. This early-out does NOT by itself
    /// close the race -- the authoritative re-check happens later, inside
    /// invoke_fenced_action() on the target's own locality.
    ///
    /// On admission, the action is wrapped in fenced_action and dispatched via
    /// hpx::async to run *on the target's own locality* (through
    /// hpx::colocated), so that the re-check performed in
    /// invoke_fenced_action() is authoritative and executes on the same thread
    /// as the wrapped action invocation.
    ///
    /// \tparam Action The HPX action type to dispatch.
    /// \tparam Ts     Types of the additional arguments forwarded to \p Action.
    ///
    /// \param target Identifier of the target component instance.
    /// \param epoch  The fencing epoch to check admission for and to
    ///               validate authoritatively on the target's locality.
    /// \param ts     Additional arguments forwarded to the action.
    ///
    /// \return A future holding the result of the dispatched action. If the
    ///         local admission check fails, an already-exceptional future is
    ///         returned immediately without an actual dispatch.
    ///
    /// \note If either the local or the remote admission check fails, the
    ///       returned future is set to an exceptional state carrying
    ///       `hpx::error::target_fenced` (same error code/message shape as the
    ///       server-side fence in invoke_fenced_action(), giving callers a
    ///       single exception type to handle regardless of which side detected
    ///       the fence), and the wrapped action is not invoked.
    ///
    /// \note The locality the caller checks is the one \p target's id names.
    ///       The id of a component that can migrate doesn't say where it
    ///       lives, though: it names the locality that created it, or the
    ///       one given as home in hpx::named_target. So for such a target
    ///       the caller's check is left out, and only the authoritative
    ///       check on the locality hpx::colocated resolves it to is made.
    ///       If that locality is lost, nothing fences the call: the returned
    ///       future gets another error once the loss is noticed, or may not
    ///       become ready at all. Wait for it with a timeout, for instance
    ///       with hpx::wait_or_handle_timeout.
    ///
    /// \note With force-disconnect tracking enabled, a migratable target stays
    ///       pinned until the wrapped action's result is ready. A migration
    ///       waits for this pin. If the action waits for a lookup of its own
    ///       target while that migration blocks the lookup, both can deadlock.
    template <typename Action, typename... Ts>
    decltype(auto) dispatch_work(
        hpx::id_type const& target, std::uint64_t const epoch, Ts&&... ts)
    {
        // Cheap, non-authoritative early-out: avoids a wasted round trip when
        // the caller's local view already shows the target fenced. This does
        // NOT by itself close the race -- the authoritative re-check happens
        // later, inside invoke_fenced_action on the target's own locality.
        //
        // The locality checked is the one target's id names. The id of a
        // component that can migrate names the locality managing it, though,
        // not the one it lives on, so for such a target there is nothing to
        // check here.
        if (!naming::detail::is_migratable(target.get_gid()) &&
            hpx::supervision::check_admission(
                naming::get_locality_from_id(target), epoch) ==
                dispatch_outcome::rejected_fenced)
        {
            // Same error code/message shape as the server-side fence, so
            // callers get one exception type to handle regardless of which side
            // detected the fence.
            return hpx::make_exceptional_future<typename Action::result_type>(
                HPX_GET_EXCEPTION(hpx::error::target_fenced,
                    hpx::throwmode::lightweight,
                    "hpx::supervision::dispatch_work",
                    "target has already latched a terminal event for this "
                    "epoch or has moved on to a newer epoch; dispatch was "
                    "fenced and the wrapped action was not invoked"));
        }

        using fenced_action = make_fenced_action_t<Action>;

        // Dispatch fenced_action to run *on target's own locality*
        // (hpx::colocated), so invoke_fenced_action's re-check above is
        // authoritative and same-thread with the wrapped Action call.
        if (naming::detail::is_migratable(target.get_gid()))
            return hpx::detail::async_colocated_impl<fenced_action, false>(
                target, Action(), target, epoch, HPX_FORWARD(Ts, ts)...);
        return hpx::async(fenced_action(), hpx::colocated(target), Action(),
            target, epoch, HPX_FORWARD(Ts, ts)...);
    }

    /// \brief Dispatch an action to \p target under supervision fencing, by
    ///        action instance argument.
    ///
    /// Convenience overload of dispatch_work() constrained to HPX action types
    /// (via `hpx::traits::is_action_v<Action>`) that accepts an action instance
    /// rather than requiring the caller to specify \p Action explicitly as a
    /// template argument. Forwards directly to the primary dispatch_work()
    /// overload.
    ///
    /// \tparam Action The HPX action type to dispatch (deduced from the
    ///                \p Action instance argument).
    /// \tparam Ts     Types of the additional arguments forwarded to \p Action.
    ///
    /// \param target Identifier of the target component instance.
    /// \param epoch  The fencing epoch to check admission for.
    /// \param ts     Additional arguments forwarded to the action.
    ///
    /// \return A future holding the result of the dispatched action. If the
    ///         local admission check fails, an already-exceptional future is
    ///         returned immediately without an actual dispatch.
    template <typename Action, typename... Ts>
        requires(hpx::traits::is_action_v<Action>)
    decltype(auto) dispatch_work(Action, hpx::id_type const& target,
        std::uint64_t const epoch, Ts&&... ts)
    {
        return dispatch_work<Action>(target, epoch, HPX_FORWARD(Ts, ts)...);
    }

    /// \brief Dispatch an action to \p peer under supervision fencing, by
    ///        discovered_peer argument.
    ///
    /// Convenience overload of dispatch_work() that dispatches directly against
    /// a discovered_peer (typically returned by fan_out_join() or
    /// discover_and_join()), forwarding to the primary dispatch_work() overload
    /// as `dispatch_work<Action>(peer.locality, peer.join_epoch, ts...)`, so
    /// callers do not need to unpack the locality/epoch pair themselves.
    ///
    /// \p peer.join_epoch is checked against unjoined_epoch first: a
    /// discovered_peer obtained from discover_peers() alone (as opposed to
    /// fan_out_join()/discover_and_join()) never calls join() and so is left
    /// at that sentinel. Dispatching against such a peer is rejected up
    /// front, using the same target_fenced exceptional future as the
    /// primary overload, rather than silently forwarding an epoch that was
    /// never actually joined.
    ///
    /// \tparam Action The action type to dispatch (deduced from the
    ///                \p Action instance argument).
    /// \tparam Ts     Types of the additional arguments forwarded to \p Action.
    ///
    /// \param peer The discovered/joined peer to dispatch to.
    /// \param ts   Additional arguments forwarded to the action.
    ///
    /// \return A future holding the result of the dispatched action. If
    ///         \p peer has not been joined, or the local admission check
    ///         fails, an already-exceptional future is returned immediately
    template <typename Action, typename... Ts>
        requires(hpx::traits::is_action_v<Action>)
    decltype(auto) dispatch_work(
        Action, discovered_peer const& peer, Ts&&... ts)
    {
        if (peer.join_epoch == unjoined_epoch)
        {
            // Peer was never joined (e.g. came from discover_peers() alone, not
            // fan_out_join()/discover_and_join()); reject up front rather than
            // silently fencing against epoch 0.
            return hpx::make_exceptional_future<
                typename Action::result_type>(HPX_GET_EXCEPTION(
                hpx::error::target_fenced, hpx::throwmode::lightweight,
                "hpx::supervision::dispatch_work",
                "peer has not completed fan_out_join()/discover_and_join() "
                "(join_epoch is un-initialized); dispatch was rejected and the "
                "wrapped action was not invoked"));
        }

        return dispatch_work<Action>(
            peer.locality, peer.join_epoch, HPX_FORWARD(Ts, ts)...);
    }
#if defined(HPX_HAVE_CXX26_REFLECTION)
#include <hpx/modules/actions_base.hpp>
    /// \brief Dispatch a reflected function to \p target under supervision
    ///        fencing, by C++26 reflection.
    ///
    /// Reflection-based overload of dispatch_work() that accepts a
    /// compile-time reflection of a free function instead of an explicit
    /// action type. Equivalent to:
    /// \code
    ///   dispatch_work<hpx::actions::reflect_action<^^fn>>(target, epoch, ts...);
    /// \endcode
    ///
    /// \tparam F    A std::meta::info reflection of the free function to dispatch.
    /// \tparam Ts   Types of the additional arguments forwarded to \p F.
    /// \param target Identifier of the target component instance.
    /// \param epoch  The fencing epoch to check admission for.
    /// \param ts     Additional arguments forwarded to the reflected function.
    /// \return See:
    ///         dispatch_work(hpx::id_type const&, std::uint64_t const, Ts&&...)
    // clang-format off
    template <std::meta::info F, typename... Ts>
        requires(std::meta::is_namespace_member(F) &&
            std::meta::is_function(F))
    decltype(auto) dispatch_work(
        hpx::id_type const& target, std::uint64_t const epoch, Ts&&... ts)
    // clang-format on
    {
        return dispatch_work<hpx::actions::reflect_action<F>>(
            target, epoch, HPX_FORWARD(Ts, ts)...);
    }
    /// \brief Dispatch a reflected function to \p peer under supervision
    ///        fencing, by C++26 reflection and discovered_peer.
    ///
    /// Reflection-based overload of dispatch_work() that accepts a
    /// compile-time reflection of a free function and a discovered_peer.
    /// Equivalent to:
    /// \code
    ///   dispatch_work(hpx::actions::reflect_action<^^fn>(), peer, ts...);
    /// \endcode
    ///
    /// \tparam F   A std::meta::info reflection of the free function to dispatch.
    /// \tparam Ts  Types of the additional arguments forwarded to \p F.
    /// \param peer The discovered/joined peer to dispatch to.
    /// \param ts   Additional arguments forwarded to the reflected function.
    /// \return See:
    ///         dispatch_work(Action, discovered_peer const&, Ts&&...)
    // clang-format off
    template <std::meta::info F, typename... Ts>
        requires(std::meta::is_namespace_member(F) &&
            std::meta::is_function(F))
    decltype(auto) dispatch_work(
        discovered_peer const& peer, Ts&&... ts)
    // clang-format on
    {
        return dispatch_work(
            hpx::actions::reflect_action<F>(), peer, HPX_FORWARD(Ts, ts)...);
    }
#endif    // HPX_HAVE_CXX26_REFLECTION
}    // namespace hpx::supervision

#include <hpx/config/warnings_suffix.hpp>

#include <hpx/supervision_dispatch/macros.hpp>
