//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

///////////////////////////////////////////////////////////////////////////////

#pragma once

#include <hpx/async_distributed/async_callback_fwd.hpp>
#include <hpx/async_distributed/async_continue.hpp>
#include <hpx/async_distributed/detail/post_callback.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/futures.hpp>

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx {

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        HPX_CXX_EXPORT template <typename Action, typename RemoteResult,
            typename Cont, typename Target, typename Callback, typename... Ts>
        hpx::future<typename traits::promise_local_result<
            typename result_of_async_continue<Action, Cont>::type>::type>
        async_continue_r_cb(
            Cont&& cont, Target const& target, Callback&& cb, Ts&&... vs)
        {
            using result_type = traits::promise_local_result<
                typename result_of_async_continue<Action, Cont>::type>::type;

            using continuation_result_type =
                hpx::traits::extract_action<Action>::remote_result_type;

            hpx::distributed::promise<result_type, RemoteResult> p;
            auto f = p.get_future();

            hpx::post_cb<Action>(hpx::actions::typed_continuation<result_type,
                                     continuation_result_type>(
                                     p.get_id(), HPX_FORWARD(Cont, cont)),
                target, HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);

            return f;
        }
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Action, typename Cont, typename Callback,
        typename... Ts>
    hpx::future<typename traits::promise_local_result<
        typename detail::result_of_async_continue<Action, Cont>::type>::type>
    async_continue_cb(
        Cont&& cont, hpx::id_type const& gid, Callback&& cb, Ts&&... vs)
    {
        using result_type = traits::promise_remote_result<typename detail::
                result_of_async_continue<Action, Cont>::type>::type;

        return detail::async_continue_r_cb<Action, result_type>(
            HPX_FORWARD(Cont, cont), gid, HPX_FORWARD(Callback, cb),
            HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Component, typename Signature,
        typename Derived, typename Cont, typename Callback, typename... Ts>
    hpx::future<typename traits::promise_local_result<
        typename detail::result_of_async_continue<Derived, Cont>::type>::type>
    async_continue_cb(
        hpx::actions::basic_action<Component, Signature, Derived> /*act*/,
        Cont&& cont, hpx::id_type const& gid, Callback&& cb, Ts&&... vs)
    {
        return async_continue_cb<Derived>(HPX_FORWARD(Cont, cont), gid,
            HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_EXPORT template <typename Action, typename Cont,
        typename DistPolicy, typename Callback, typename... Ts>
        requires(traits::is_distribution_policy_v<DistPolicy>)
    hpx::future<typename traits::promise_local_result<
        typename detail::result_of_async_continue<Action, Cont>::type>::type>
    async_continue_cb(
        Cont&& cont, DistPolicy const& policy, Callback&& cb, Ts&&... vs)
    {
        using result_type = traits::promise_remote_result<typename detail::
                result_of_async_continue<Action, Cont>::type>::type;

        return detail::async_continue_r_cb<Action, result_type>(
            HPX_FORWARD(Cont, cont), policy, HPX_FORWARD(Callback, cb),
            HPX_FORWARD(Ts, vs)...);
    }

    HPX_CXX_EXPORT template <typename Component, typename Signature,
        typename Derived, typename Cont, typename DistPolicy, typename Callback,
        typename... Ts>
        requires(traits::is_distribution_policy_v<DistPolicy>)
    hpx::future<typename traits::promise_local_result<
        typename detail::result_of_async_continue<Derived, Cont>::type>::type>
    async_continue_cb(
        hpx::actions::basic_action<Component, Signature, Derived> /*act*/,
        Cont&& cont, DistPolicy const& policy, Callback&& cb, Ts&&... vs)
    {
        return async_continue_cb<Derived>(HPX_FORWARD(Cont, cont), policy,
            HPX_FORWARD(Callback, cb), HPX_FORWARD(Ts, vs)...);
    }
}    // namespace hpx

#if defined(HPX_HAVE_CXX26_REFLECTION)

namespace hpx {

    /// \brief Reflection-based async_continue_cb overload targeting a gid.
    ///
    /// \tparam F        A std::meta::info reflection of a free function.
    /// \tparam Cont     Continuation type.
    /// \tparam Callback Callback type invoked on completion.
    /// \tparam Ts       Additional arguments forwarded to the action.
    /// \param cont      The continuation to invoke on completion.
    /// \param gid       The target locality id.
    /// \param cb        The callback invoked on completion.
    /// \param vs        Additional arguments forwarded to the action.
    // clang-format off
    HPX_CXX_EXPORT template <std::meta::info F, typename Cont,
        typename Callback, typename... Ts>
        requires(std::meta::is_namespace_member(F) &&
            std::meta::is_function(F))
    auto async_continue_cb(
        Cont&& cont, hpx::id_type const& gid, Callback&& cb, Ts&&... vs)
    // clang-format on
    {
        return hpx::async_continue_cb<hpx::actions::reflect_action<F>>(
            HPX_FORWARD(Cont, cont), gid, HPX_FORWARD(Callback, cb),
            HPX_FORWARD(Ts, vs)...);
    }

    /// \brief Reflection-based async_continue_cb overload targeting a distribution policy.
    ///
    /// \tparam F          A std::meta::info reflection of a free function.
    /// \tparam Cont       Continuation type.
    /// \tparam DistPolicy Distribution policy type.
    /// \tparam Callback   Callback type invoked on completion.
    /// \tparam Ts         Additional arguments forwarded to the action.
    /// \param cont        The continuation to invoke on completion.
    /// \param policy      The distribution policy.
    /// \param cb          The callback invoked on completion.
    /// \param vs          Additional arguments forwarded to the action.
    // clang-format off
    HPX_CXX_EXPORT template <std::meta::info F, typename Cont,
        typename DistPolicy, typename Callback, typename... Ts>
        requires(std::meta::is_namespace_member(F) &&
            std::meta::is_function(F) &&
            traits::is_distribution_policy_v<DistPolicy>)
    auto async_continue_cb(
        Cont&& cont, DistPolicy const& policy, Callback&& cb, Ts&&... vs)
    // clang-format on
    {
        return hpx::async_continue_cb<hpx::actions::reflect_action<F>>(
            HPX_FORWARD(Cont, cont), policy, HPX_FORWARD(Callback, cb),
            HPX_FORWARD(Ts, vs)...);
    }

}    // namespace hpx
#endif    // HPX_HAVE_CXX26_REFLECTION
