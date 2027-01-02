//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // With datapar, the kind also carries the lane count of the policy
    // (policy_traits<ExPolicy>::num_lanes) and its backend
    // (policy_datapar_backend_t), which the datapar overloads ask for, and it
    // answers the mappings to_simd and to_non_simd (they forward to the member
    // functions) as the policies do.
    template <bool Vectorpack, bool Unsequenced, std::size_t Lanes,
        typename Backend>
        requires(!std::is_void_v<Backend>)
    struct policy_kind<Vectorpack, Unsequenced, Lanes, Backend>
    {
        static constexpr bool is_vectorpack = Vectorpack;
        static constexpr bool is_unsequenced = Unsequenced;
        static constexpr std::size_t num_lanes = Lanes;

        using datapar_backend = Backend;

        // the vectorpack policies aren't unsequenced policies
        static constexpr policy_kind<true, false, Lanes, Backend>
        to_simd() noexcept
        {
            return {};
        }

        // a kind of a policy that isn't a vectorpack one maps to itself
        static constexpr policy_kind<false, Unsequenced, 0, Backend>
        to_non_simd() noexcept
        {
            return {};
        }
    };

    // (all policies have a backend)
    template <typename ExPolicy, bool Unsequenced>
        requires requires {
            typename hpx::parallel::traits::policy_datapar_backend_t<ExPolicy>;
        }
    struct policy_kind_of<ExPolicy, Unsequenced>
    {
        using type =
            policy_kind<hpx::execution::policy_traits<ExPolicy>::is_vectorpack,
                Unsequenced, hpx::execution::policy_traits<ExPolicy>::num_lanes,
                hpx::parallel::traits::policy_datapar_backend_t<ExPolicy>>;
    };

    // The loops of the vectorpack policies call their function with packs.
    template <typename ExPolicy>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    struct element_wise_policy<ExPolicy>
    {
        using type =
            std::decay_t<decltype(hpx::execution::experimental::to_non_simd(
                std::declval<ExPolicy>()))>;
    };
}    // namespace hpx::parallel::detail

#endif
