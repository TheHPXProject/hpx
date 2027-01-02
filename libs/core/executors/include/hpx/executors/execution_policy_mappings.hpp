//  Copyright (c) 2022-2026 Hartmut Kaiser
//  Copyright (c) 2026 Sai Charan Arvapally
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file execution_policy_mappings.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::execution::experimental {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Tag>
    struct is_execution_policy_mapping : std::false_type
    {
    };

    /// Indicates whether a type is an execution-policy mapping.
    HPX_CXX_CORE_EXPORT template <typename Tag>
    inline constexpr bool is_execution_policy_mapping_v =
        is_execution_policy_mapping<Tag>::value;

    ///////////////////////////////////////////////////////////////////////////
    // Return the matching non-parallel (sequenced) execution policy
    HPX_CXX_CORE_EXPORT inline constexpr struct to_non_par_t
    {
        /// Returns the target's non-parallel mapping.
        template <typename Target>
            requires(requires(Target const& t) { t.to_non_par(); })
        constexpr decltype(auto) operator()(Target const& target) const
        {
            return target.to_non_par();
        }

        /// Returns a policy that is already non-parallel.
        template <execution_policy ExPolicy>
            requires(!requires(ExPolicy const& t) { t.to_non_par(); })
        constexpr decltype(auto) operator()(ExPolicy&& policy) const noexcept
        {
            static_assert(!hpx::is_parallel_execution_policy_v<ExPolicy>,
                "must not be a parallel execution policy");
            return std::forward<ExPolicy>(policy);
        }
    } to_non_par{};

    template <>
    struct is_execution_policy_mapping<to_non_par_t> : std::true_type
    {
    };

    // Return the matching parallel execution policy
    HPX_CXX_CORE_EXPORT inline constexpr struct to_par_t
    {
        /// Returns the target's parallel mapping.
        template <typename Target>
            requires(requires(Target const& t) { t.to_par(); })
        constexpr decltype(auto) operator()(Target const& target) const
        {
            return target.to_par();
        }

        /// Returns a policy that is already parallel.
        template <execution_policy ExPolicy>
            requires(!requires(ExPolicy const& t) { t.to_par(); })
        constexpr decltype(auto) operator()(ExPolicy&& policy) const noexcept
        {
            static_assert(hpx::is_parallel_execution_policy_v<ExPolicy>,
                "must be a parallel execution policy");
            return std::forward<ExPolicy>(policy);
        }
    } to_par{};

    template <>
    struct is_execution_policy_mapping<to_par_t> : std::true_type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // Return the matching non-task (synchronous) execution policy
    HPX_CXX_CORE_EXPORT inline constexpr struct to_non_task_t
    {
        /// Returns the target's non-task mapping.
        template <typename Target>
            requires(requires(Target const& t) { t.to_non_task(); })
        constexpr decltype(auto) operator()(Target const& target) const
        {
            return target.to_non_task();
        }

        /// Returns a policy that is already non-task.
        template <execution_policy ExPolicy>
            requires(!requires(ExPolicy const& t) { t.to_non_task(); })
        constexpr decltype(auto) operator()(ExPolicy&& policy) const noexcept
        {
            static_assert(!hpx::is_async_execution_policy_v<ExPolicy>,
                "must not be an asynchronous (task) execution policy");
            return std::forward<ExPolicy>(policy);
        }
    } to_non_task{};

    template <>
    struct is_execution_policy_mapping<to_non_task_t> : std::true_type
    {
    };

    // Return the matching task (asynchronous) execution policy
    HPX_CXX_CORE_EXPORT inline constexpr struct to_task_t
    {
        /// Returns the target's task mapping.
        template <typename Target>
            requires(requires(Target const& t) { t.to_task(); })
        constexpr decltype(auto) operator()(Target const& target) const
        {
            return target.to_task();
        }

        /// Returns a policy that is already a task policy.
        template <execution_policy ExPolicy>
            requires(!requires(ExPolicy const& t) { t.to_task(); })
        constexpr decltype(auto) operator()(ExPolicy&& policy) const noexcept
        {
            static_assert(hpx::is_async_execution_policy_v<ExPolicy>,
                "must be an asynchronous (task) execution policy");
            return std::forward<ExPolicy>(policy);
        }
    } to_task{};

    template <>
    struct is_execution_policy_mapping<to_task_t> : std::true_type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    // Return the matching non-unsequenced execution policy
    HPX_CXX_CORE_EXPORT inline constexpr struct to_non_unseq_t
    {
        /// Returns the target's non-unsequenced mapping.
        template <typename Target>
            requires(requires(Target const& t) { t.to_non_unseq(); })
        constexpr decltype(auto) operator()(Target const& target) const
        {
            return target.to_non_unseq();
        }

        /// Returns a policy that is already non-unsequenced.
        template <execution_policy ExPolicy>
            requires(!requires(ExPolicy const& t) { t.to_non_unseq(); })
        constexpr decltype(auto) operator()(ExPolicy&& policy) const noexcept
        {
            static_assert(!hpx::is_unsequenced_execution_policy_v<ExPolicy>,
                "must not be an unsequenced execution policy");
            return std::forward<ExPolicy>(policy);
        }
    } to_non_unseq{};

    template <>
    struct is_execution_policy_mapping<to_non_unseq_t> : std::true_type
    {
    };

    // Return the matching unsequenced execution policy
    HPX_CXX_CORE_EXPORT inline constexpr struct to_unseq_t
    {
        /// Returns the target's unsequenced mapping.
        template <typename Target>
            requires(requires(Target const& t) { t.to_unseq(); })
        constexpr decltype(auto) operator()(Target const& target) const
        {
            return target.to_unseq();
        }

        /// Returns a policy that is already unsequenced.
        template <execution_policy ExPolicy>
            requires(!requires(ExPolicy const& t) { t.to_unseq(); })
        constexpr decltype(auto) operator()(ExPolicy&& policy) const noexcept
        {
            static_assert(hpx::is_unsequenced_execution_policy_v<ExPolicy>,
                "must be an unsequenced execution policy");
            return std::forward<ExPolicy>(policy);
        }
    } to_unseq{};

    template <>
    struct is_execution_policy_mapping<to_unseq_t> : std::true_type
    {
    };
}    // namespace hpx::execution::experimental
