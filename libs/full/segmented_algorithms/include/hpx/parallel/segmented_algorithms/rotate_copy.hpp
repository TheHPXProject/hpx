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
#include <hpx/parallel/segmented_algorithms/copy.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::segmented {

    /// Copy a rotated segmented range to a segmented destination.
    /// \param first The beginning of the source range.
    /// \param middle The element copied first.
    /// \param last The end of the source range.
    /// \param dest The beginning of the destination range.
    /// \returns The end of the copied destination range.
    HPX_CXX_EXPORT template <typename SegIter, typename OutIter>
        requires(hpx::segmented_iterator<SegIter> &&
            hpx::segmented_iterator<OutIter>)
    OutIter hpx_invoke(hpx::rotate_copy_t, SegIter first, SegIter middle,
        SegIter last, OutIter dest)
    {
        static_assert(hpx::traits::is_forward_iterator_v<SegIter>,
            "Requires at least forward iterator.");

        return hpx::copy(
            first, middle, hpx::copy(middle, last, HPX_MOVE(dest)));
    }

    /// Copy a rotated segmented range with the given execution policy.
    /// \param policy The execution policy used for both copies.
    /// \param first The beginning of the source range.
    /// \param middle The element copied first.
    /// \param last The end of the source range.
    /// \param dest The beginning of the destination range.
    /// \returns The end of the copied destination range, or a future to it
    ///          for a task policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter,
        typename OutIter>
        requires(hpx::execution_policy<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            hpx::segmented_iterator<OutIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, OutIter>
    hpx_invoke(hpx::rotate_copy_t, ExPolicy&& policy, SegIter first,
        SegIter middle, SegIter last, OutIter dest)
    {
        static_assert(hpx::traits::is_forward_iterator_v<SegIter>,
            "Requires at least forward iterator.");

        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            auto executor = policy.executor();
            return hpx::async(executor,
                [policy = HPX_FORWARD(ExPolicy, policy), first, middle, last,
                    dest = HPX_MOVE(dest)]() mutable {
                    auto const non_task_policy =
                        policy(hpx::execution::non_task);
                    auto output = hpx::copy(
                        non_task_policy, middle, last, HPX_MOVE(dest));
                    return hpx::copy(
                        non_task_policy, first, middle, HPX_MOVE(output));
                });
        }
        else
        {
            auto first_copy = hpx::copy(policy, middle, last, HPX_MOVE(dest));
            return hpx::copy(policy, first, middle, HPX_MOVE(first_copy));
        }
    }
}    // namespace hpx::segmented
