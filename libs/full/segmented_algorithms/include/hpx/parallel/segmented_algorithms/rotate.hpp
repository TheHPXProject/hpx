//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/parallel/segmented_algorithms/reverse.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    /// Rotate a bidirectional segmented range using three bounded reversals.
    /// Each reversal finishes before the next one begins, so a destination
    /// partition never overwrites values still needed by another reversal.
    template <typename ExPolicy, typename SegIter>
    SegIter segmented_rotate(
        ExPolicy const& policy, SegIter first, SegIter middle, SegIter last)
    {
        SegIter result = first;
        std::advance(result, std::distance(middle, last));

        if (first != middle && middle != last)
        {
            hpx::reverse(policy, first, middle);
            hpx::reverse(policy, middle, last);
            hpx::reverse(policy, first, last);
        }
        return result;
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Rotate a distributed range in place.
    /// \param first The beginning of the range.
    /// \param middle The element that becomes the first element.
    /// \param last The end of the range.
    /// \returns The new position of the element originally at first.
    HPX_CXX_EXPORT template <typename SegIter>
        requires(hpx::segmented_iterator<SegIter> &&
            std::bidirectional_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::rotate_t, SegIter first, SegIter middle, SegIter last)
    {
        return hpx::parallel::detail::segmented_rotate(
            hpx::execution::seq, first, middle, last);
    }

    /// Rotate a distributed range using an execution policy.
    /// \param policy The policy used for the partition exchanges.
    /// \param first The beginning of the range.
    /// \param middle The element that becomes the first element.
    /// \param last The end of the range.
    /// \returns The new position of the element originally at first, or a
    ///          future to that iterator for a task policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            std::bidirectional_iterator<SegIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, SegIter>
    hpx_invoke(hpx::rotate_t, ExPolicy&& policy, SegIter first, SegIter middle,
        SegIter last)
    {
        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            auto executor = policy.executor();
            return hpx::async(executor,
                [policy = HPX_FORWARD(ExPolicy, policy), first, middle,
                    last]() mutable {
                    return hpx::parallel::detail::segmented_rotate(
                        policy(hpx::execution::non_task), first, middle, last);
                });
        }
        else
        {
            return hpx::parallel::detail::segmented_rotate(
                policy, first, middle, last);
        }
    }
}    // namespace hpx::segmented
