//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>

#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES) &&                           \
    defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <execution>
#endif

namespace hpx::parallel::detail {

    // Scheduler-executor policies compose through the algorithm's sender
    // implementation. An executor tied to the caller cannot be sent to a
    // partition owner.
    template <typename Policy>
    concept segmented_execution_policy = hpx::execution_policy<Policy> &&
        !hpx::execution_policy_has_scheduler_executor_v<Policy>;

    template <segmented_execution_policy Policy>
    constexpr Policy normalize_segmented_policy(Policy policy)
    {
        return policy;
    }

#if defined(HPX_HAVE_CXX17_STD_EXECUTION_POLICES)
    constexpr auto normalize_segmented_policy(std::execution::sequenced_policy)
    {
        return hpx::execution::seq;
    }

    constexpr auto normalize_segmented_policy(std::execution::parallel_policy)
    {
        return hpx::execution::par;
    }

    constexpr auto normalize_segmented_policy(
        std::execution::parallel_unsequenced_policy)
    {
        return hpx::execution::par_unseq;
    }

#if defined(HPX_HAVE_CXX20_STD_EXECUTION_POLICES)
    constexpr auto normalize_segmented_policy(
        std::execution::unsequenced_policy)
    {
        return hpx::execution::unseq;
    }
#endif
#endif
}    // namespace hpx::parallel::detail
