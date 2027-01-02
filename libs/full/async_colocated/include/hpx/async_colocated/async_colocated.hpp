//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/async_colocated/async_colocated_fwd.hpp>
#include <hpx/async_colocated/functional/colocated_helpers.hpp>
#include <hpx/async_colocated/macros.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <type_traits>
#include <utility>
#endif

namespace hpx::detail {

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    HPX_CXX_EXPORT template <typename Action>
    struct pinned_colocated_action;

    // The local completion keeps the pin until the action (including a nested
    // future result) is done. Forward the original wire value directly, so
    // the destination performs the usual remote-to-local result conversion.
    HPX_CXX_EXPORT template <typename Action>
    struct pinned_colocated_reply
    {
        using remote_result = typename Action::remote_result_type;
        using signature =
            std::conditional_t<std::is_same_v<remote_result, util::unused_type>,
                void(hpx::id_type), void(hpx::id_type, remote_result)>;

        typename Action::continuation_type reply;

        void operator()(hpx::id_type done)
        {
            reply.trigger();
            hpx::trigger_lco_event(done);
        }

        void operator()(hpx::id_type done, remote_result result)
        {
            if constexpr (traits::is_future_v<remote_result> ||
                traits::is_client_v<remote_result>)
            {
                if (result.valid())
                {
                    auto state = traits::detail::get_shared_state(result);
                    reply.trigger_value(HPX_MOVE(result));
                    state->set_on_completed([done = HPX_MOVE(done)] {
                        hpx::trigger_lco_event(done);
                    });
                    return;
                }
            }
            reply.trigger_value(HPX_MOVE(result));
            hpx::trigger_lco_event(done);
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned int)
        {
            ar & reply;
        }
    };

    // The wrapped action delivers its own result. The outer continuation
    // exists so that a failed parcel send can still signal the reply LCO.
    HPX_CXX_EXPORT template <typename Action>
    struct pinned_forward_success
    {
        void operator()(hpx::id_type) const noexcept {}
    };

    template <typename Action>
    struct pinned_colocated_invocation
    {
        using arguments_type = typename Action::arguments_type;

        static void post(hpx::id_type const& host, hpx::id_type anchor,
            naming::address addr, arguments_type arguments,
            typename Action::continuation_type reply)
        {
            using action = pinned_colocated_action<Action>;
            typename action::continuation_type on_forward(
                reply.get_id(), pinned_forward_success<Action>{});
            hpx::post<action>(HPX_MOVE(on_forward), host, HPX_MOVE(anchor),
                HPX_MOVE(addr), HPX_MOVE(arguments), HPX_MOVE(reply));
        }

        static void call(hpx::id_type anchor, naming::address addr,
            arguments_type arguments, typename Action::continuation_type reply)
        {
            // Forwarding may move the continuation before a send throws.
            auto const destination = reply.get_id();
            hpx::detail::try_catch_exception_ptr(
                [&] { dispatch(anchor, addr, arguments, reply); },
                [&](std::exception_ptr const& ep) {
                    hpx::set_lco_error(destination, ep);
                });
        }

        static void dispatch(hpx::id_type& anchor, naming::address& addr,
            arguments_type& arguments,
            typename Action::continuation_type& reply)
        {
            auto const here =
                naming::get_id_from_locality_id(agas::get_locality_id());
            auto pin_if_current = [&anchor](naming::address const& local) {
                return agas::was_object_migrated(
                    anchor.get_gid(), local.address_, [&local] {
                        auto const pin = components::pinner(local.type_);
                        if (!pin || !local.address_)
                            HPX_THROW_EXCEPTION(hpx::error::bad_component_type,
                                "async_colocated",
                                "anchor has no live instance to pin");
                        return pin(local.address_);
                    });
            };
            std::pair<bool, components::pinned_ptr> state;
            for (;;)
            {
                if (!addr || !naming::is_locality(addr.locality_))
                    HPX_THROW_EXCEPTION(hpx::error::no_success,
                        "async_colocated", "anchor has no executing locality");
                hpx::id_type host(
                    addr.locality_, hpx::id_type::management_type::unmanaged);
                if (host != here)
                {
                    pinned_colocated_invocation<Action>::post(host,
                        HPX_MOVE(anchor), HPX_MOVE(addr), HPX_MOVE(arguments),
                        HPX_MOVE(reply));
                    return;
                }
                state = pin_if_current(addr);
                if (!state.first)
                    break;
                // Migration overtook the address sent by the AGAS home.
                addr = agas::resolve(hpx::launch::sync, anchor);
            }

            hpx::distributed::promise<void> completed;
            auto done = completed.get_future();
            typename Action::continuation_type local_reply(completed.get_id(),
                pinned_colocated_reply<Action>{HPX_MOVE(reply)});
            hpx::invoke_fused(
                [&](auto&&... args) {
                    hpx::post<Action>(HPX_MOVE(local_reply), here,
                        HPX_FORWARD(decltype(args), args)...);
                },
                HPX_MOVE(arguments));
            done.get();
        }
    };

    template <typename Action>
    struct pinned_colocated_action
      : hpx::actions::make_action<
            decltype(&pinned_colocated_invocation<Action>::call),
            &pinned_colocated_invocation<Action>::call,
            pinned_colocated_action<Action>>::type
    {
    };

    // Runs on the AGAS home with the result of its colocation lookup. The
    // original continuation travels with the action through any later move.
    HPX_CXX_EXPORT template <typename Action, typename Continuation,
        typename BoundArguments = typename Action::arguments_type>
    struct pinned_colocated_continuation
    {
        hpx::id_type anchor;
        BoundArguments arguments;
        Continuation continuation;

        typename Action::local_result_type operator()(
            hpx::id_type lco, hpx::id_type host)
        {
            // The continuation runs on the AGAS home. Resolve there so the
            // destination can pin immediately on the usual, unmigrated path.
            static_cast<void>(
                util::functional::extract_locality{}(host, anchor));
            // Evaluate nested bind expressions on the lookup locality with the
            // same reply id and colocation result as bound_action::post_c.
            auto values = hpx::invoke_fused(
                [&](auto&&... args) {
                    return typename Action::arguments_type(
                        detail::bind_eval<decltype(args), 2>::call(
                            HPX_FORWARD(decltype(args), args), lco, host)...);
                },
                HPX_MOVE(arguments));
            auto addr = agas::resolve(hpx::launch::sync, anchor);
            if (!addr || !naming::is_locality(addr.locality_))
                HPX_THROW_EXCEPTION(hpx::error::no_success, "async_colocated",
                    "anchor has no executing locality");
            host = hpx::id_type(
                addr.locality_, hpx::id_type::management_type::unmanaged);
            if constexpr (std::is_same_v<Continuation, util::unused_type>)
                pinned_colocated_invocation<Action>::post(host,
                    HPX_MOVE(anchor), HPX_MOVE(addr), HPX_MOVE(values),
                    typename Action::continuation_type(HPX_MOVE(lco)));
            else
                pinned_colocated_invocation<Action>::post(host,
                    HPX_MOVE(anchor), HPX_MOVE(addr), HPX_MOVE(values),
                    HPX_MOVE(continuation));
            return typename Action::local_result_type();
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned int)
        {
            ar & anchor & arguments & continuation;
        }
    };
#endif

    HPX_CXX_EXPORT template <typename Action,
        typename Ts = Action::arguments_type>
    struct async_colocated_bound_action;

    template <typename Action, typename... Ts>
    struct async_colocated_bound_action<Action, hpx::tuple<Ts...>>
    {
        using type = hpx::detail::bound_action<Action,
            hpx::util::make_index_pack<1 + sizeof...(Ts)>,
            hpx::detail::bound<hpx::util::functional::extract_locality,
                hpx::util::index_pack<0, 1>, hpx::detail::placeholder<2ul>,
                hpx::id_type>,
            Ts...>;
    };

    ///////////////////////////////////////////////////////////////////////////
    template <typename Action, bool Pin = true, typename F,
        typename Continuation, typename... Ts>
    auto dispatch_colocated_action(hpx::id_type const& id, F&& dispatch,
        Continuation&& continuation, Ts&&... vs)
    {
        auto host = hpx::bind(
            util::functional::extract_locality(), placeholders::_2, id);
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        if constexpr (Pin)
        {
            if (naming::detail::is_migratable(id.get_gid()))
            {
                using arguments_type = std::conditional_t<
                    ((hpx::is_bind_expression_v<std::decay_t<Ts>> ||
                         hpx::is_placeholder_v<std::decay_t<Ts>> != 0) ||
                        ...),
                    hpx::tuple<std::decay_t<Ts>...>,
                    typename Action::arguments_type>;
                return dispatch(pinned_colocated_continuation<Action,
                    std::decay_t<Continuation>, arguments_type>{id,
                    arguments_type(HPX_FORWARD(Ts, vs)...),
                    HPX_FORWARD(Continuation, continuation)});
            }
        }
#endif
        auto bound = hpx::bind<Action>(HPX_MOVE(host), HPX_FORWARD(Ts, vs)...);
        if constexpr (std::is_same_v<std::decay_t<Continuation>,
                          util::unused_type>)
            return dispatch(
                util::functional::async_continuation(HPX_MOVE(bound)));
        else
            return dispatch(util::functional::async_continuation(
                HPX_MOVE(bound), HPX_FORWARD(Continuation, continuation)));
    }

    // The promise of a call colocated with an object: the call is executed on
    // the locality the object lives on. The reply comes from there, so the
    // call is tracked as a call to that locality, or as a call to the object
    // if it can be migrated (see parcelset::detail::outstanding_call). The
    // receiving locality pins a migratable anchor until the action finishes.
    HPX_CXX_EXPORT template <typename Result, typename RemoteResult>
    class colocated_promise
      : public hpx::distributed::promise<Result, RemoteResult>
    {
    public:
        // Invoke f, which sends the parcel of the call. Let the loss of the
        // locality the object lives on complete the call if no result
        // arrives.
        template <typename F>
        void send([[maybe_unused]] naming::gid_type const& object, F&& f)
        {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            auto& shared_state = *this->shared_state_;

            // this has to happen before the parcel is sent
            if (naming::detail::is_migratable(object))
            {
                shared_state.track_object(object);
            }
            else if (std::uint32_t const locality =
                         naming::get_locality_id_from_gid(object);
                locality != agas::get_locality_id())
            {
                // the object lives on the locality managing its id
                if (!shared_state.track(locality))
                {
                    return;    // completed already, the locality is leaving
                }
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
    };

    // As async_continue_r, for a call colocated with the given object.
    HPX_CXX_EXPORT template <typename Action, typename RemoteResult,
        typename Cont>
    hpx::future<typename traits::promise_local_result<
        typename result_of_async_continue<Action, Cont>::type>::type>
    async_colocated_r(Cont&& cont, hpx::id_type const& service_target,
        naming::gid_type const& object)
    {
        using result_type = traits::promise_local_result<
            typename result_of_async_continue<Action, Cont>::type>::type;

        using continuation_result_type =
            hpx::traits::extract_action<Action>::remote_result_type;

        colocated_promise<result_type, RemoteResult> p;
        auto f = p.get_future();

        p.send(object, [&]() {
            hpx::post<Action>(hpx::actions::typed_continuation<result_type,
                                  continuation_result_type>(
                                  p.get_id(), HPX_FORWARD(Cont, cont)),
                service_target, object);
        });

        return f;
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Action, bool Pin, typename... Ts>
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Action>::remote_result_type>>
    async_colocated_impl(hpx::id_type const& id, Ts&&... vs)
    {
        // Attach the requested action as a continuation to a resolve_async
        // call on the locality responsible for the target gid.
        hpx::id_type service_target(
            agas::primary_namespace::get_service_instance(id.get_gid()),
            hpx::id_type::management_type::unmanaged);

        using remote_result_type =
            hpx::traits::extract_action<Action>::remote_result_type;
        using action_type = agas::server::primary_namespace::colocate_action;

        return dispatch_colocated_action<Action, Pin>(
            id,
            [&](auto&& next) {
                return detail::async_colocated_r<action_type,
                    remote_result_type>(HPX_FORWARD(decltype(next), next),
                    service_target, id.get_gid());
            },
            util::unused, HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Action, typename... Ts>
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Action>::remote_result_type>>
    async_colocated(hpx::id_type const& id, Ts&&... vs)
    {
        return async_colocated_impl<Action, true>(id, HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Component, typename Signature,
        typename Derived, typename... Ts>
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Derived>::remote_result_type>>
    async_colocated(
        hpx::actions::basic_action<Component, Signature, Derived> /*act*/,
        hpx::id_type const& id, Ts&&... vs)
    {
        return async_colocated<Derived>(id, HPX_FORWARD(Ts, vs)...);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Action, typename Continuation,
        typename... Ts>
        requires(traits::is_continuation_v<Continuation>)
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Action>::remote_result_type>>
    async_colocated(Continuation&& cont, hpx::id_type const& id, Ts&&... vs)
    {
        // Attach the requested action as a continuation to a resolve_async
        // call on the locality responsible for the target gid.
        hpx::id_type service_target(
            agas::primary_namespace::get_service_instance(id.get_gid()),
            hpx::id_type::management_type::unmanaged);

        using remote_result_type =
            hpx::traits::extract_action<Action>::remote_result_type;
        using action_type = agas::server::primary_namespace::colocate_action;

        return dispatch_colocated_action<Action>(
            id,
            [&](auto&& next) {
                return detail::async_colocated_r<action_type,
                    remote_result_type>(HPX_FORWARD(decltype(next), next),
                    service_target, id.get_gid());
            },
            HPX_FORWARD(Continuation, cont), HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Continuation, typename Component,
        typename Signature, typename Derived, typename... Ts>
        requires(traits::is_continuation_v<Continuation>)
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Derived>::remote_result_type>>
    async_colocated(Continuation&& cont,
        hpx::actions::basic_action<Component, Signature, Derived> /*act*/,
        hpx::id_type const& id, Ts&&... vs)
    {
        return async_colocated<Derived>(
            HPX_FORWARD(Continuation, cont), id, HPX_FORWARD(Ts, vs)...);
    }
}    // namespace hpx::detail
