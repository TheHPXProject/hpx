//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c)      2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/memory.hpp>

#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>

#include <hpx/async_distributed/detail/locality_disconnected.hpp>
#include <hpx/async_distributed/detail/post.hpp>
#include <hpx/async_distributed/detail/post_callback.hpp>
#include <hpx/async_distributed/detail/post_implementations_fwd.hpp>
#include <hpx/async_distributed/promise.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <memory>
#include <system_error>
#include <type_traits>
#include <utility>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::lcos {

#if defined(HPX_HAVE_NETWORKING)
    namespace detail {

        template <typename Result>
        struct parcel_write_handler
        {
            hpx::intrusive_ptr<detail::promise_data<Result>> shared_state;

            void operator()(
                std::error_code const& ec, parcelset::parcel const& p)
            {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
                // the call may have been completed already because its
                // destination was removed
                if (ec && !shared_state->claim_completion())
                {
                    return;
                }
#endif

                // any error in the parcel layer will be stored in the future
                // object
                if (ec)
                {
                    // A lost destination is reported as
                    // locality_was_disconnected (see
                    // parcelset::is_locality_lost_error()), whatever the
                    // category of the error the parcel layer passed on.
                    if (parcelset::is_locality_lost_error(ec) ||
                        hpx::detail::locality_is_disconnected(
                            p.destination_locality_id()))
                    {
                        // The error names the destination, so that the
                        // caller can tell its loss from that of another
                        // locality (see parcelset::is_locality_lost_error(
                        // std::exception_ptr const&, std::uint32_t)).
                        std::exception_ptr exception =
                            parcelset::with_lost_locality(
                                HPX_GET_EXCEPTION(
                                    hpx::error_code(
                                        hpx::error::locality_was_disconnected,
                                        hpx::throwmode::lightweight),
                                    "packaged_action::parcel_write_handler",
                                    parcelset::dump_parcel(p)),
                                p.destination_locality_id());
                        shared_state->set_exception(exception);
                    }
                    else
                    {
                        std::exception_ptr exception = HPX_GET_EXCEPTION(ec,
                            "packaged_action::parcel_write_handler",
                            parcelset::dump_parcel(p));
                        shared_state->set_exception(exception);
                    }
                }
            }
        };

        template <typename Result, typename Callback>
        struct parcel_write_handler_cb
        {
            hpx::intrusive_ptr<detail::promise_data<Result>> shared_state;
            Callback cb;

            void operator()(
                std::error_code const& ec, parcelset::parcel const& p)
            {
#if defined(HPX_HAVE_FORCE_DISCONNECT)
                // the call may have been completed already because its
                // destination was removed
                if (ec && !shared_state->claim_completion())
                {
                    cb(ec, p);
                    return;
                }
#endif

                // any error in the parcel layer will be stored in the future
                // object
                if (ec)
                {
                    // A lost destination is reported as
                    // locality_was_disconnected (see
                    // parcelset::is_locality_lost_error()), whatever the
                    // category of the error the parcel layer passed on.
                    if (parcelset::is_locality_lost_error(ec) ||
                        hpx::detail::locality_is_disconnected(
                            p.destination_locality_id()))
                    {
                        // The error names the destination, so that the
                        // caller can tell its loss from that of another
                        // locality (see parcelset::is_locality_lost_error(
                        // std::exception_ptr const&, std::uint32_t)).
                        std::exception_ptr exception =
                            parcelset::with_lost_locality(
                                HPX_GET_EXCEPTION(
                                    hpx::error_code(
                                        hpx::error::locality_was_disconnected,
                                        hpx::throwmode::lightweight),
                                    "packaged_action::parcel_write_handler",
                                    parcelset::dump_parcel(p)),
                                p.destination_locality_id());
                        shared_state->set_exception(exception);
                    }
                    else
                    {
                        std::exception_ptr exception = HPX_GET_EXCEPTION(ec,
                            "packaged_action::parcel_write_handler_cb",
                            parcelset::dump_parcel(p));
                        shared_state->set_exception(exception);
                    }
                }

                // invoke user supplied callback
                cb(ec, p);
            }
        };
    }    // namespace detail
#endif

    ///////////////////////////////////////////////////////////////////////////
    /// A packaged_action can be used by a single \a thread to invoke a
    /// (remote) action and wait for the result. The result is expected to be
    /// sent back to the packaged_action using the LCO's set_event action
    ///
    /// A packaged_action is one of the simplest synchronization primitives
    /// provided by HPX. It allows to synchronize on an eager evaluated remote
    /// operation returning a result of the type \a Result.
    ///
    /// \tparam Action   The template parameter \a Action defines the action
    ///                  to be executed by this packaged_action instance. The
    ///                  arguments \a arg0,... \a argN are used as parameters
    ///                  for this action.
    /// \tparam Result   The template parameter \a Result defines the type this
    ///                  packaged_action is expected to return from its
    ///                  associated
    ///                  future \a packaged_action#get_future.
    /// \tparam DirectExecute The template parameter \a DirectExecute is an
    ///                  optimization aid allowing to execute the action
    ///                  directly if the target is local (without spawning a
    ///                  new thread for this). This template does not have to be
    ///                  supplied explicitly as it is derived from the template
    ///                  parameter \a Action.
    ///
    /// \note            The action executed using the packaged_action as a
    ///                  continuation must return a value of a type convertible
    ///                  to the type as specified by the template parameter
    ///                  \a Result.
    HPX_CXX_EXPORT template <typename Action, typename Result,
        bool DirectExecute>
    class packaged_action;

    ///////////////////////////////////////////////////////////////////////////
    /// A packaged action that is executed asynchronously.
    template <typename Action, typename Result>
    class packaged_action<Action, Result, /*DirectExecute=*/false>
      : public hpx::distributed::promise<Result,
            typename hpx::traits::extract_action<Action>::remote_result_type>
    {
    protected:
        using action_type = hpx::traits::extract_action<Action>::type;
        using remote_result_type = action_type::remote_result_type;
        using base_type = hpx::distributed::promise<Result, remote_result_type>;

        // Calls are tracked only if HPX supports force_disconnect. Otherwise
        // the functions below do nothing beyond what is needed without it, and
        // the destination is always zero.
        struct call_destination
        {
            // the locality the call is sent to
            std::uint32_t locality = 0;

            // the object the call is sent to, if it can be migrated
            naming::gid_type object;
        };

        static call_destination get_destination(
            [[maybe_unused]] hpx::id_type const& id,
            [[maybe_unused]] naming::address const& addr = naming::address())
        {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            // The id of an object that can be migrated names the locality
            // managing the id, the object may live elsewhere, and it may be
            // migrated while the call is on its way (the parcel is forwarded
            // then). The call follows the object: it is affected by the loss
            // of the locality the object lives on (see
            // outstanding_call::track_object).
            if (naming::detail::is_migratable(id.get_gid()))
            {
                return {naming::invalid_locality_id, id.get_gid()};
            }

            if (addr)
            {
                return {naming::get_locality_id_from_gid(addr.locality_), {}};
            }
            return {naming::get_locality_id_from_id(id), {}};
#else
            return {};
#endif
        }

        // Invoke f, which sends the parcel of the call owning the given shared
        // state. Let the removal of the destination complete the call if no
        // result arrives.
        template <typename SharedState, typename F>
        static void invoke_tracked([[maybe_unused]] SharedState& shared_state,
            [[maybe_unused]] call_destination const& destination, F&& f)
        {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            // this has to happen before the parcel is sent
            if (destination.object)
            {
                shared_state.track_object(destination.object);
            }
            else if (destination.locality != agas::get_locality_id())
            {
                shared_state.track(destination.locality);
            }

            try
            {
                HPX_FORWARD(F, f)();
            }
            catch (...)
            {
                // the caller stores the exception in the shared state, unless
                // the call was completed already
                if (shared_state.claim_completion())
                {
                    throw;
                }
            }
#else
            HPX_FORWARD(F, f)();
#endif
        }

        // As invoke_tracked, once the deferred task sends the parcel.
        template <typename F>
        void set_tracked_task(
            [[maybe_unused]] call_destination const& destination, F&& f)
        {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            // the shared state owns the task and outlives its execution
            this->shared_state_->set_task(
                [data = this->shared_state_.get(), destination,
                    f = HPX_FORWARD(F, f)]() mutable {
                    invoke_tracked(*data, destination, f);
                });
#else
            this->shared_state_->set_task(HPX_FORWARD(F, f));
#endif
        }

        ///////////////////////////////////////////////////////////////////////
        template <typename... Ts>
        void do_post(naming::address&& addr, hpx::id_type const& id,
            hpx::launch policy, Ts&&... vs)
        {
            LLCO_(info).format("packaged_action::do_post({}, {}) args({})",
                hpx::actions::detail::get_action_name<action_type>(), id,
                sizeof...(Ts));

#if defined(HPX_HAVE_NETWORKING)
            auto&& f =
                detail::parcel_write_handler<Result>{this->shared_state_};
#else
            auto shared_state = this->shared_state_;
            auto&& f = [shared_state = HPX_MOVE(shared_state)]() {};
#endif
            naming::address resolved_addr(this->resolve());
            hpx::id_type cont_id(this->get_id(false));
            naming::detail::set_dont_store_in_cache(cont_id);

            this->shared_state_->mark_as_started();

            call_destination const destination = get_destination(id, addr);
            invoke_tracked(*this->shared_state_, destination, [&]() {
                hpx::post_p_cb<action_type>(
                    actions::typed_continuation<Result, remote_result_type>(
                        HPX_MOVE(cont_id), HPX_MOVE(resolved_addr)),
                    HPX_MOVE(addr), id, policy, HPX_MOVE(f),
                    HPX_FORWARD(Ts, vs)...);
            });
        }

        template <typename... Ts>
        void do_post(hpx::id_type const& id, hpx::launch policy, Ts&&... vs)
        {
            LLCO_(info).format("packaged_action::do_post({}, {}) args({})",
                hpx::actions::detail::get_action_name<action_type>(), id,
                sizeof...(Ts));

#if defined(HPX_HAVE_NETWORKING)
            auto&& f =
                detail::parcel_write_handler<Result>{this->shared_state_};
#else
            auto shared_state = this->shared_state_;
            auto&& f = [shared_state = HPX_MOVE(shared_state)]() {};
#endif

            naming::address resolved_addr(this->resolve());
            hpx::id_type cont_id(this->get_id(false));
            naming::detail::set_dont_store_in_cache(cont_id);

            this->shared_state_->mark_as_started();

            call_destination const destination = get_destination(id);
            invoke_tracked(*this->shared_state_, destination, [&]() {
                hpx::post_p_cb<action_type>(
                    actions::typed_continuation<Result, remote_result_type>(
                        HPX_MOVE(cont_id), HPX_MOVE(resolved_addr)),
                    id, policy, HPX_MOVE(f), HPX_FORWARD(Ts, vs)...);
            });
        }

        template <typename Callback, typename... Ts>
        void do_post_cb(naming::address&& addr, hpx::id_type const& id,
            hpx::launch policy, Callback&& cb, Ts&&... vs)
        {
            LLCO_(info).format("packaged_action::do_post_cb({}, {}) args({})",
                hpx::actions::detail::get_action_name<action_type>(), id,
                sizeof...(Ts));

#if defined(HPX_HAVE_NETWORKING)
            using callback_type = std::decay_t<Callback>;
            auto&& f = detail::parcel_write_handler_cb<Result, callback_type>{
                this->shared_state_, HPX_FORWARD(Callback, cb)};
#else
            auto shared_state = this->shared_state_;
            auto&& f = [shared_state = HPX_MOVE(shared_state),
                           cb = HPX_FORWARD(Callback, cb)]() { cb(); };
#endif

            naming::address resolved_addr(this->resolve());
            hpx::id_type cont_id(this->get_id(false));
            naming::detail::set_dont_store_in_cache(cont_id);

            this->shared_state_->mark_as_started();

            call_destination const destination = get_destination(id, addr);
            invoke_tracked(*this->shared_state_, destination, [&]() {
                if (addr)
                {
                    hpx::post_p_cb<action_type>(
                        actions::typed_continuation<Result, remote_result_type>(
                            HPX_MOVE(cont_id), HPX_MOVE(resolved_addr)),
                        HPX_MOVE(addr), id, policy, HPX_MOVE(f),
                        HPX_FORWARD(Ts, vs)...);
                }
                else
                {
                    hpx::post_p_cb<action_type>(
                        actions::typed_continuation<Result, remote_result_type>(
                            HPX_MOVE(cont_id), HPX_MOVE(resolved_addr)),
                        id, policy, HPX_MOVE(f), HPX_FORWARD(Ts, vs)...);
                }
            });
        }

        template <typename Callback, typename... Ts>
        void do_post_cb(hpx::id_type const& id, hpx::launch policy,
            Callback&& cb, Ts&&... vs)
        {
            LLCO_(info).format("packaged_action::do_post_cb({}, {}) args({})",
                hpx::actions::detail::get_action_name<action_type>(), id,
                sizeof...(Ts));

#if defined(HPX_HAVE_NETWORKING)
            using callback_type = std::decay_t<Callback>;
            auto&& f = detail::parcel_write_handler_cb<Result, callback_type>{
                this->shared_state_, HPX_FORWARD(Callback, cb)};
#else
            auto shared_state = this->shared_state_;
            auto&& f = [shared_state = HPX_MOVE(shared_state),
                           cb = HPX_FORWARD(Callback, cb)]() { cb(); };
#endif

            naming::address resolved_addr(this->resolve());
            hpx::id_type cont_id(this->get_id(false));
            naming::detail::set_dont_store_in_cache(cont_id);

            this->shared_state_->mark_as_started();

            call_destination const destination = get_destination(id);
            invoke_tracked(*this->shared_state_, destination, [&]() {
                hpx::post_p_cb<action_type>(
                    actions::typed_continuation<Result, remote_result_type>(
                        HPX_MOVE(cont_id), HPX_MOVE(resolved_addr)),
                    id, policy, HPX_MOVE(f), HPX_FORWARD(Ts, vs)...);
            });
        }

    public:
        // Construct a (non-functional) instance of an \a packaged_action. To
        // use this instance its member function \a post needs to be directly
        // called.
        packaged_action()
          : base_type(std::allocator_arg, hpx::util::internal_allocator<>{})
        {
        }

        template <typename Allocator>
        packaged_action(std::allocator_arg_t, Allocator const& alloc)
          : base_type(std::allocator_arg, alloc)
        {
        }

        template <typename... Ts>
        void post(hpx::id_type const& id, Ts&&... vs)
        {
            constexpr launch::async_policy policy(
                actions::action_priority<action_type>(),
                actions::action_stacksize<action_type>());
            do_post(id, policy, HPX_FORWARD(Ts, vs)...);
        }

        template <typename... Ts>
        void post(naming::address&& addr, hpx::id_type const& id, Ts&&... vs)
        {
            constexpr launch::async_policy policy(
                actions::action_priority<action_type>(),
                actions::action_stacksize<action_type>());
            do_post(HPX_MOVE(addr), id, policy, HPX_FORWARD(Ts, vs)...);
        }

        template <typename Callback, typename... Ts>
        void post_cb(hpx::id_type const& id, Callback&& cb, Ts&&... vs)
        {
            constexpr launch::async_policy policy(
                actions::action_priority<action_type>(),
                actions::action_stacksize<action_type>());
            do_post_cb(
                id, policy, HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);
        }

        template <typename Callback, typename... Ts>
        void post_cb(naming::address&& addr, hpx::id_type const& id,
            Callback&& cb, Ts&&... vs)
        {
            constexpr launch::async_policy policy(
                actions::action_priority<action_type>(),
                actions::action_stacksize<action_type>());
            do_post_cb(HPX_MOVE(addr), id, policy, HPX_FORWARD(Callback, cb),
                HPX_FORWARD(Ts, vs)...);
        }

        template <typename... Ts>
        void post_p(hpx::id_type const& id, hpx::launch policy, Ts&&... vs)
        {
            do_post(id, policy, HPX_FORWARD(Ts, vs)...);
        }

        template <typename... Ts>
        void post_p(naming::address&& addr, hpx::id_type const& id,
            hpx::launch policy, Ts&&... vs)
        {
            do_post(HPX_MOVE(addr), id, policy, HPX_FORWARD(Ts, vs)...);
        }

        template <typename Callback, typename... Ts>
        void post_p_cb(hpx::id_type const& id, hpx::launch policy,
            Callback&& cb, Ts&&... vs)
        {
            do_post_cb(
                id, policy, HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);
        }

        template <typename Callback, typename... Ts>
        void post_p_cb(naming::address&& addr, hpx::id_type const& id,
            hpx::launch policy, Callback&& cb, Ts&&... vs)
        {
            do_post_cb(HPX_MOVE(addr), id, policy, HPX_FORWARD(Callback, cb),
                HPX_FORWARD(Ts, vs)...);
        }

        ///////////////////////////////////////////////////////////////////////
        template <typename... Ts>
        void post_deferred(naming::address&& addr, hpx::id_type const& id,
            hpx::launch policy, Ts&&... vs)
        {
            LLCO_(info).format(
                "packaged_action::post_deferred({}, {}) args({})",
                hpx::actions::detail::get_action_name<action_type>(), id,
                sizeof...(Ts));

#if defined(HPX_HAVE_NETWORKING)
            auto&& f =
                detail::parcel_write_handler<Result>{this->shared_state_};
#else
            auto shared_state = this->shared_state_;
            auto&& f = [shared_state = HPX_MOVE(shared_state)]() {};
#endif

            hpx::id_type cont_id(this->get_id(false));
            naming::detail::set_dont_store_in_cache(cont_id);

            call_destination const destination = get_destination(id, addr);
            auto fut = hpx::functional::post_c_p_cb<action_type>(cont_id,
                HPX_MOVE(addr), id, policy, HPX_MOVE(f),
                HPX_FORWARD(Ts, vs)...);

            set_tracked_task(destination, HPX_MOVE(fut));
        }

        template <typename Callback, typename... Ts>
        void post_deferred_cb(naming::address&& addr, hpx::id_type const& id,
            hpx::launch policy, Callback&& cb, Ts&&... vs)
        {
            LLCO_(info).format(
                "packaged_action::post_deferred({}, {}) args({})",
                hpx::actions::detail::get_action_name<action_type>(), id,
                sizeof...(Ts));

#if defined(HPX_HAVE_NETWORKING)
            using callback_type = std::decay_t<Callback>;
            auto&& f = detail::parcel_write_handler_cb<Result, callback_type>{
                this->shared_state_, HPX_FORWARD(Callback, cb)};
#else
            auto shared_state = this->shared_state_;
            auto&& f = [shared_state = HPX_MOVE(shared_state),
                           cb = HPX_FORWARD(Callback, cb)]() { cb(); };
#endif

            hpx::id_type cont_id(this->get_id(false));
            naming::detail::set_dont_store_in_cache(cont_id);

            call_destination const destination = get_destination(id, addr);
            auto fut = hpx::functional::post_c_p_cb<action_type>(cont_id,
                HPX_MOVE(addr), id, policy, HPX_MOVE(f),
                HPX_FORWARD(Ts, vs)...);

            set_tracked_task(destination, HPX_MOVE(fut));
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    /// A packaged action that supports direct execution.
    template <typename Action, typename Result>
    class packaged_action<Action, Result, /*DirectExecute=*/true>
      : public packaged_action<Action, Result, /*DirectExecute=*/false>
    {
        using action_type = packaged_action<Action, Result,
            /*DirectExecute=*/false>::action_type;

    public:
        /// Construct a (non-functional) instance of a \a packaged_action. To
        /// use this instance its member function \a post needs to be directly
        /// called.
        packaged_action()
          : packaged_action<Action, Result, false>(
                std::allocator_arg, hpx::util::internal_allocator<>{})
        {
        }

        template <typename Allocator>
        packaged_action(std::allocator_arg_t, Allocator const& alloc)
          : packaged_action<Action, Result, false>(std::allocator_arg, alloc)
        {
        }

        ///////////////////////////////////////////////////////////////////////
        template <typename... Ts>
        void post(hpx::id_type const& id, Ts&&... vs)
        {
            using action_type = hpx::traits::extract_action_t<Action>;
            using component_type = action_type::component_type;

            if (hpx::detail::locality_is_disconnected(id))
            {
                hpx::detail::throw_locality_disconnected(id);
            }

            [[maybe_unused]] std::pair<bool, components::pinned_ptr> r;
            naming::address addr;

            if constexpr (traits::component_supports_migration<
                              component_type>::call())
            {
                auto f = [id](naming::address const& addr) {
                    return traits::action_was_object_migrated<Action>::call(
                        id, addr.address_);
                };

                if (agas::is_local_address_cached(id, addr, r, HPX_MOVE(f)) &&
                    !r.first)
                {
                    HPX_ASSERT(traits::component_type_is_compatible<
                        component_type>::call(addr));

                    // local, direct execution
                    this->shared_state_->mark_as_started();
                    auto&& result = action_type::execute_function(
                        addr.address_, addr.type_, HPX_FORWARD(Ts, vs)...);
                    this->shared_state_->set_remote_data(HPX_MOVE(result));
                    return;
                }

                // fall through
            }
            else
            {
                // non-migratable objects
                if (agas::is_local_address_cached(id, addr))
                {
                    HPX_ASSERT(traits::component_type_is_compatible<
                        component_type>::call(addr));

                    // local, direct execution
                    this->shared_state_->mark_as_started();
                    auto&& result = action_type::execute_function(
                        addr.address_, addr.type_, HPX_FORWARD(Ts, vs)...);
                    this->shared_state_->set_remote_data(HPX_MOVE(result));
                    return;
                }

                // fall through
            }

            // remote execution
            constexpr launch::sync_policy policy(
                actions::action_priority<action_type>(),
                actions::action_stacksize<action_type>());
            this->do_post(id, policy, HPX_FORWARD(Ts, vs)...);
        }

        template <typename... Ts>
        void post(naming::address&& addr, hpx::id_type const& id, Ts&&... vs)
        {
            using action_type = hpx::traits::extract_action_t<Action>;
            using component_type = action_type::component_type;

            if (hpx::detail::locality_is_disconnected(id))
            {
                hpx::detail::throw_locality_disconnected(id);
            }

            if (addr &&
                naming::get_locality_id_from_gid(addr.locality_) ==
                    agas::get_locality_id())
            {
                HPX_ASSERT(
                    traits::component_type_is_compatible<component_type>::call(
                        addr));

                if constexpr (traits::component_supports_migration<
                                  component_type>::call())
                {
                    HPX_ASSERT(
                        !traits::action_was_object_migrated<action_type>::call(
                            id, addr.address_)
                            .first);
                    HPX_ASSERT(hpx::detail::pin_count_is_valid<component_type>(
                        addr.address_));
                }

                // local, direct execution
                this->shared_state_->mark_as_started();
                auto&& result = action_type::execute_function(
                    addr.address_, addr.type_, HPX_FORWARD(Ts, vs)...);
                this->shared_state_->set_remote_data(HPX_MOVE(result));
                return;
            }

            // remote execution
            constexpr launch::sync_policy policy(
                actions::action_priority<action_type>(),
                actions::action_stacksize<action_type>());
            this->do_post(HPX_MOVE(addr), id, policy, HPX_FORWARD(Ts, vs)...);
        }

        template <typename Callback, typename... Ts>
        void post_cb(hpx::id_type const& id, Callback&& cb, Ts&&... vs)
        {
            using action_type = hpx::traits::extract_action_t<Action>;
            using component_type = action_type::component_type;

            if (hpx::detail::locality_is_disconnected(id))
            {
                hpx::detail::throw_locality_disconnected(id);
            }

            [[maybe_unused]] std::pair<bool, components::pinned_ptr> r;
            naming::address addr;

            if constexpr (traits::component_supports_migration<
                              component_type>::call())
            {
                auto f = [id](naming::address const& addr) {
                    return traits::action_was_object_migrated<Action>::call(
                        id, addr.address_);
                };

                if (agas::is_local_address_cached(id, addr, r, HPX_MOVE(f)) &&
                    !r.first)
                {
                    // local, direct execution
                    this->shared_state_->mark_as_started();
                    auto&& result = action_type::execute_function(
                        addr.address_, addr.type_, HPX_FORWARD(Ts, vs)...);
                    this->shared_state_->set_remote_data(HPX_MOVE(result));

                    hpx::detail::invoke_callback(HPX_FORWARD(Callback, cb));
                    return;
                }

                // fall through
            }
            else
            {
                // non-migratable objects
                if (agas::is_local_address_cached(id, addr))
                {
                    HPX_ASSERT(traits::component_type_is_compatible<
                        component_type>::call(addr));

                    // local, direct execution
                    this->shared_state_->mark_as_started();
                    auto&& result = action_type::execute_function(
                        addr.address_, addr.type_, HPX_FORWARD(Ts, vs)...);
                    this->shared_state_->set_remote_data(HPX_MOVE(result));

                    hpx::detail::invoke_callback(HPX_FORWARD(Callback, cb));
                    return;
                }

                // fall through
            }

            // remote execution
            constexpr launch::sync_policy policy(
                actions::action_priority<action_type>(),
                actions::action_stacksize<action_type>());
            this->do_post_cb(
                id, policy, HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);
        }

        template <typename Callback, typename... Ts>
        void post_cb(naming::address&& addr, hpx::id_type const& id,
            Callback&& cb, Ts&&... vs)
        {
            if (hpx::detail::locality_is_disconnected(id))
            {
                hpx::detail::throw_locality_disconnected(id);
            }

            if (addr &&
                naming::get_locality_id_from_gid(addr.locality_) ==
                    agas::get_locality_id())
            {
                using component_type = Action::component_type;
                HPX_ASSERT(
                    traits::component_type_is_compatible<component_type>::call(
                        addr));

                if constexpr (traits::component_supports_migration<
                                  component_type>::call())
                {
                    HPX_ASSERT(
                        !traits::action_was_object_migrated<action_type>::call(
                            id, addr.address_)
                            .first);
                    HPX_ASSERT(hpx::detail::pin_count_is_valid<component_type>(
                        addr.address_));
                }

                // local, direct execution
                this->shared_state_->mark_as_started();
                auto&& result = action_type::execute_function(
                    addr.address_, addr.type_, HPX_FORWARD(Ts, vs)...);
                this->shared_state_->set_remote_data(HPX_MOVE(result));

                hpx::detail::invoke_callback(HPX_FORWARD(Callback, cb));
                return;
            }

            // remote execution
            constexpr launch::sync_policy policy(
                actions::action_priority<action_type>(),
                actions::action_stacksize<action_type>());
            this->do_post_cb(HPX_MOVE(addr), id, policy,
                HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);
        }
    };
}    // namespace hpx::lcos

#if defined(HPX_HAVE_CXX26_REFLECTION)
#include <hpx/modules/actions_base.hpp>

namespace hpx::lcos {

    /// \brief Reflection-based packaged_action alias.
    ///
    /// Allows using hpx::lcos::reflect_packaged_action<^^func> directly
    /// without defining an explicit action type.
    ///
    /// \tparam F  A std::meta::info reflection of a free function.
    template <std::meta::info F>
        requires(std::meta::is_namespace_member(F) && std::meta::is_function(F))
    using reflect_packaged_action =
        packaged_action<hpx::actions::reflect_action<F>,
            typename hpx::actions::reflect_action<F>::result_type>;

}    // namespace hpx::lcos
#endif    // HPX_HAVE_CXX26_REFLECTION
