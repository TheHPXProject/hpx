//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/parallel/segmented_algorithms/remove_copy.hpp>

namespace hpx::segmented {
    /// Compact elements unequal to the supplied value in input order.
    /// \returns The new logical end of the segmented range.
    HPX_CXX_EXPORT template <hpx::segmented_iterator I, typename T>
    auto hpx_invoke(hpx::remove_t, I first, I last, T const& value)
    {
        return parallel::detail::run_remove_copy(
            execution::seq, first, last, first, value);
    }

    /// Compact elements unequal to the supplied value in input order.
    /// \returns The new logical end of the segmented range.
    HPX_CXX_EXPORT template <hpx::execution_policy ExPolicy,
        hpx::segmented_iterator I, typename T>
        requires(!hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
    auto hpx_invoke(
        hpx::remove_t, ExPolicy&& policy, I first, I last, T const& value)
    {
        return parallel::detail::run_remove_copy(
            HPX_FORWARD(ExPolicy, policy), first, last, first, value);
    }
}    // namespace hpx::segmented
