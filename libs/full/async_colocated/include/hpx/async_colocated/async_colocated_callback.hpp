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
#include <hpx/modules/futures.hpp>

#include <hpx/async_colocated/async_colocated.hpp>
#include <hpx/async_colocated/async_colocated_callback_fwd.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <utility>
#endif

namespace hpx::detail {

    // As async_continue_r_cb, for a call colocated with the given object (see
    // async_colocated_r).
    HPX_CXX_EXPORT template <typename Action, typename RemoteResult,
        typename Cont, typename Callback>
    hpx::future<typename traits::promise_local_result<
        typename result_of_async_continue<Action, Cont>::type>::type>
    async_colocated_r_cb(Cont&& cont, hpx::id_type const& service_target,
        Callback&& cb, naming::gid_type const& object)
    {
        using result_type = traits::promise_local_result<
            typename result_of_async_continue<Action, Cont>::type>::type;

        using continuation_result_type =
            hpx::traits::extract_action<Action>::remote_result_type;

        if (locality_is_disconnected(service_target))
        {
            invoke_callback(HPX_FORWARD(Callback, cb),
                make_system_error_code(hpx::error::locality_was_disconnected));
            return hpx::make_exceptional_future<result_type>(
                get_locality_disconnected_exception(service_target));
        }

        colocated_promise<result_type, RemoteResult> p;
        auto f = p.get_future();

        p.send(object, [&]() {
            hpx::post_cb<Action>(hpx::actions::typed_continuation<result_type,
                                     continuation_result_type>(
                                     p.get_id(), HPX_FORWARD(Cont, cont)),
                service_target, HPX_FORWARD(Callback, cb), object);
        });

        return f;
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Action, typename Callback, typename... Ts>
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Action>::remote_result_type>>
    async_colocated_cb(hpx::id_type const& id, Callback&& cb, Ts&&... vs)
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
            [&](auto&& bound) {
                return detail::async_colocated_r_cb<action_type,
                    remote_result_type>(
                    util::functional::async_continuation(HPX_MOVE(bound)),
                    service_target, HPX_FORWARD(Callback, cb), id.get_gid());
            },
            HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Component, typename Signature,
        typename Derived, typename Callback, typename... Ts>
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Derived>::remote_result_type>>
    async_colocated_cb(
        hpx::actions::basic_action<Component, Signature, Derived> /*act*/,
        hpx::id_type const& id, Callback&& cb, Ts&&... vs)
    {
        return async_colocated_cb<Derived>(
            id, HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Action, typename Continuation,
        typename Callback, typename... Ts>
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Action>::remote_result_type>>
    async_colocated_cb(
        Continuation&& cont, hpx::id_type const& id, Callback&& cb, Ts&&... vs)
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
            [&](auto&& bound) {
                return detail::async_colocated_r_cb<action_type,
                    remote_result_type>(
                    util::functional::async_continuation(
                        HPX_MOVE(bound), HPX_FORWARD(Continuation, cont)),
                    service_target, HPX_FORWARD(Callback, cb), id.get_gid());
            },
            HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Continuation, typename Component,
        typename Signature, typename Derived, typename Callback, typename... Ts>
    hpx::future<traits::promise_local_result_t<
        typename hpx::traits::extract_action<Derived>::remote_result_type>>
    async_colocated_cb(Continuation&& cont,
        hpx::actions::basic_action<Component, Signature, Derived> /*act*/,
        hpx::id_type const& id, Callback&& cb, Ts&&... vs)
    {
        return async_colocated_cb<Derived>(HPX_FORWARD(Continuation, cont), id,
            HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);
    }
}    // namespace hpx::detail
