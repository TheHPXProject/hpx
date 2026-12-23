//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The datapar backend an execution policy runs its vector kernels on:
//
//   policy.with(hpx::execution::datapar_backend::eve): the tags of the
//       backends are executor parameters, so a policy carries a backend in
//       its parameters type; they combine with other parameters, joined
//       (policy.with(datapar_backend::eve, num_cores(4))) or rebound onto the
//       policy's parameters (policy.with(rebind_executor_parameters(
//       policy.parameters(), datapar_backend::eve)))
//   hpx::parallel::traits::executor_datapar_backend_t<Executor>: the backend
//       an executor declares (a member type datapar_backend), void if none
//   hpx::parallel::traits::policy_datapar_backend_t<ExPolicy>: the backend of
//       a policy, the first that applies: the backend in its parameters, the
//       backend its executor declares, the configured backend
//
// A backend is a property of the policy type: every mapping of a policy
// (to_simd, to_non_simd, to task, ...) keeps its executor and parameters, and
// with them its backend.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

#include <hpx/execution/executors/execution_parameters.hpp>
#include <hpx/execution/executors/rebind_executor_parameters.hpp>
#include <hpx/execution/traits/policy_traits.hpp>
#include <hpx/execution/traits/vector_pack_backend.hpp>
#include <hpx/execution/traits/vector_pack_type.hpp>
#include <hpx/modules/execution_base.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <cstddef>
#include <functional>
#include <type_traits>
#endif

// the tags of the backends are executor parameters (without any of the
// parameters' functions: the defaults apply); like the primary template, this
// takes references to them as well
template <typename Backend>
struct hpx::traits::is_executor_parameters<Backend,
    std::enable_if_t<
        hpx::parallel::traits::is_datapar_backend_v<std::decay_t<Backend>>>>
  : std::true_type
{
};

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////////
    // The backend named by an executor parameters object: the tag itself, the
    // tag among joined parameters (at most one), the tag of the parameters
    // rebound onto others (the rebound ones first); void if none.
    HPX_CXX_CORE_EXPORT template <typename Parameters, typename Enable = void>
    struct parameters_datapar_backend
    {
        using type = void;
    };

    HPX_CXX_CORE_EXPORT template <typename Parameters>
    using parameters_datapar_backend_t =
        parameters_datapar_backend<std::decay_t<Parameters>>::type;

    template <typename Backend>
    struct parameters_datapar_backend<Backend,
        std::enable_if_t<is_datapar_backend_v<Backend>>>
    {
        using type = Backend;
    };

    template <typename Parameters>
    struct parameters_datapar_backend<std::reference_wrapper<Parameters>>
      : parameters_datapar_backend<std::decay_t<Parameters>>
    {
    };

    namespace detail {

        // the first of the backends that isn't void, void if none
        template <typename... Backends>
        struct first_datapar_backend
        {
            using type = void;
        };

        template <typename Backend, typename... Backends>
        struct first_datapar_backend<Backend, Backends...>
        {
            using type = std::conditional_t<std::is_void_v<Backend>,
                typename first_datapar_backend<Backends...>::type, Backend>;
        };
    }    // namespace detail

    template <typename... Parameters>
    struct parameters_datapar_backend<hpx::execution::experimental::detail::
            executor_parameters<Parameters...>>
    {
        static_assert(
            (static_cast<int>(
                 !std::is_void_v<parameters_datapar_backend_t<Parameters>>) +
                ...) <= 1,
            "Passing more than one datapar backend is not possible");

        using type = detail::first_datapar_backend<
            parameters_datapar_backend_t<Parameters>...>::type;
    };

    template <typename Wrapped, typename Wrapping>
    struct parameters_datapar_backend<
        hpx::execution::experimental::wrapped_params<Wrapped, Wrapping>>
    {
        using type = detail::first_datapar_backend<
            parameters_datapar_backend_t<Wrapping>,
            parameters_datapar_backend_t<Wrapped>>::type;
    };

    ///////////////////////////////////////////////////////////////////////////
    // The backend an executor declares as a member type datapar_backend (an
    // executor whose work runs on other hardware than the cores of the build),
    // void if none.
    HPX_CXX_CORE_EXPORT template <typename Executor>
    struct executor_datapar_backend
    {
        using type = void;
    };

    template <typename Executor>
        requires requires { typename Executor::datapar_backend; }
    struct executor_datapar_backend<Executor>
    {
        using type = Executor::datapar_backend;
    };

    HPX_CXX_CORE_EXPORT template <typename Executor>
    using executor_datapar_backend_t =
        executor_datapar_backend<std::decay_t<Executor>>::type;

    ///////////////////////////////////////////////////////////////////////////
    // The backend of an execution policy: the one in its parameters, the one
    // its executor declares, or the configured backend. A type that isn't a
    // policy but stands for one (hpx::parallel::detail::policy_kind) names it
    // as a member type datapar_backend.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct policy_datapar_backend
    {
        using type = default_datapar_backend_t;
    };

    template <typename ExPolicy>
        requires requires {
            typename ExPolicy::executor_type;
            typename ExPolicy::executor_parameters_type;
        }
    struct policy_datapar_backend<ExPolicy>
    {
        using type = detail::first_datapar_backend<
            parameters_datapar_backend_t<
                typename ExPolicy::executor_parameters_type>,
            executor_datapar_backend_t<typename ExPolicy::executor_type>,
            default_datapar_backend_t>::type;
    };

    template <typename ExPolicy>
        requires requires { typename ExPolicy::datapar_backend; } &&
        (!requires { typename ExPolicy::executor_type; })
    struct policy_datapar_backend<ExPolicy>
    {
        using type = ExPolicy::datapar_backend;
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    using policy_datapar_backend_t =
        policy_datapar_backend<std::decay_t<ExPolicy>>::type;

    ///////////////////////////////////////////////////////////////////////////
    // The packs an algorithm uses: those of the backend Backend with N lanes
    // (N == 0: the native number). The datapar loops and kernels take this as
    // one template parameter.
    HPX_CXX_CORE_EXPORT template <std::size_t N = 0,
        typename Backend = default_datapar_backend_t>
    struct datapar_packs
    {
        static constexpr std::size_t lanes = N;
        using backend = Backend;
    };

    // The pack of elements of type T, with N lanes instead if given (N == 1:
    // the pack for the elements before and after the whole packs).
    HPX_CXX_CORE_EXPORT template <typename Packs, typename T,
        std::size_t N = Packs::lanes>
    using datapar_pack_t =
        vector_pack_type_t<T, N, void, typename Packs::backend>;

    // The packs of an execution policy.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    using policy_datapar_packs_t = datapar_packs<
        hpx::execution::policy_traits<std::decay_t<ExPolicy>>::num_lanes,
        policy_datapar_backend_t<ExPolicy>>;
}    // namespace hpx::parallel::traits

#endif
