//  Copyright (c) 2022-2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file execution_policy_mappings.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/executors/execution_policy_mappings.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::execution::experimental {

    ///////////////////////////////////////////////////////////////////////////
    // Return the matching non-simd (vectorpack) execution policy
    HPX_CXX_CORE_EXPORT inline constexpr struct to_non_simd_t
    {
        // Forward to member function if available
        template <typename Target>
            requires requires(Target const& t) { t.to_non_simd(); }
        constexpr decltype(auto) operator()(Target const& target) const
        {
            return target.to_non_simd();
        }

        // any non-simd policy just returns itself
        template <execution_policy ExPolicy>
            requires(!requires(ExPolicy const& t) { t.to_non_simd(); })
        constexpr decltype(auto) operator()(ExPolicy&& policy) const noexcept
        {
            static_assert(!hpx::is_vectorpack_execution_policy_v<ExPolicy>,
                "must not be a simd (vectorpack) execution policy");
            return std::forward<ExPolicy>(policy);
        }
    } to_non_simd{};

    template <>
    struct is_execution_policy_mapping<to_non_simd_t> : std::true_type
    {
    };

    // Return the matching simd (vectorpack) execution policy
    HPX_CXX_CORE_EXPORT inline constexpr struct to_simd_t
    {
        // Forward to member function if available
        template <typename Target>
            requires requires(Target const& t) { t.to_simd(); }
        constexpr decltype(auto) operator()(Target const& target) const
        {
            return target.to_simd();
        }

        // any simd policy just returns itself
        template <execution_policy ExPolicy>
            requires(!requires(ExPolicy const& t) { t.to_simd(); })
        constexpr decltype(auto) operator()(ExPolicy&& policy) const noexcept
        {
            static_assert(hpx::is_vectorpack_execution_policy_v<ExPolicy>,
                "must be a simd (vectorpack) execution policy");
            return std::forward<ExPolicy>(policy);
        }
    } to_simd{};

    template <>
    struct is_execution_policy_mapping<to_simd_t> : std::true_type
    {
    };
}    // namespace hpx::execution::experimental

#endif
