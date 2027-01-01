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
#include <hpx/parallel/segmented_algorithms/detail/transfer.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <cstddef>
#include <exception>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    /// Shift a segmented range in source order to preserve overlapping values.
    HPX_CXX_EXPORT template <typename SegIter, typename Size>
    SegIter segmented_shift_left(SegIter first, SegIter last, Size n)
    {
        if constexpr (std::is_signed_v<Size>)
        {
            if (n <= 0)
                return last;
        }
        else if (n == 0)
        {
            return last;
        }

        auto const distance = std::distance(first, last);
        if (static_cast<std::size_t>(n) >= static_cast<std::size_t>(distance))
        {
            return first;
        }

        SegIter middle = first;
        std::advance(middle, static_cast<decltype(distance)>(n));

        // A forward move is safe for this overlap: destinations precede their
        // sources. A parallel copy could overwrite a source before it is read.
        return hpx::move(hpx::execution::seq, middle, last, first);
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Shift a segmented range left by \a n positions.
    /// \returns The end of the retained range. The trailing values are valid
    ///          but unspecified when \a n is smaller than the range length.
    HPX_CXX_EXPORT template <typename SegIter, typename Size>
        requires(hpx::traits::is_iterator_v<SegIter> &&
            hpx::traits::is_segmented_iterator_v<SegIter> &&
            std::is_integral_v<Size>)
    SegIter hpx_invoke(hpx::shift_left_t, SegIter first, SegIter last, Size n)
    {
        static_assert(std::forward_iterator<SegIter>,
            "Requires at least forward iterator.");

        return hpx::parallel::detail::segmented_shift_left(first, last, n);
    }

    /// Shift a segmented range left by \a n positions using an execution
    /// policy. Task policies return a future for the end of the retained range.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter, typename Size>
        requires(hpx::execution_policy<ExPolicy> &&
            hpx::segmented_iterator<SegIter> && std::is_integral_v<Size>)
    decltype(auto) hpx_invoke(hpx::shift_left_t, ExPolicy&& policy,
        SegIter first, SegIter last, Size n)
    {
        static_assert(std::forward_iterator<SegIter>,
            "Requires at least forward iterator.");

        using result =
            hpx::parallel::util::detail::algorithm_result<ExPolicy, SegIter>;
        if constexpr (hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
        {
            namespace ex = hpx::execution::experimental;
            auto operation =
                ex::schedule(policy.executor().sched()) | ex::then([=] {
                    return hpx::parallel::detail::segmented_shift_left(
                        first, last, n);
                });
            return result::get(HPX_MOVE(operation));
        }
        else if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            return result::get(hpx::parallel::execution::async_execute(
                policy.executor(), [first, last, n] {
                    if constexpr (hpx::is_unsequenced_execution_policy_v<
                                      ExPolicy>)
                    {
                        try
                        {
                            return hpx::parallel::detail::segmented_shift_left(
                                first, last, n);
                        }
                        catch (...)
                        {
                            std::terminate();
                        }
                    }
                    else
                    {
                        return hpx::parallel::detail::segmented_shift_left(
                            first, last, n);
                    }
                }));
        }
        else if constexpr (hpx::is_unsequenced_execution_policy_v<ExPolicy>)
        {
            auto run = [first, last, n] {
                try
                {
                    return hpx::parallel::detail::segmented_shift_left(
                        first, last, n);
                }
                catch (...)
                {
                    std::terminate();
                }
            };
            if constexpr (hpx::is_rebound_execution_policy_v<ExPolicy>)
                return result::get(hpx::parallel::execution::sync_execute(
                    policy.executor(), HPX_MOVE(run)));
            else
                return result::get(run());
        }
        else if constexpr (hpx::is_rebound_execution_policy_v<ExPolicy>)
        {
            return result::get(hpx::parallel::execution::sync_execute(
                policy.executor(), [first, last, n] {
                    return hpx::parallel::detail::segmented_shift_left(
                        first, last, n);
                }));
        }
        else
        {
            return result::get(
                hpx::parallel::detail::segmented_shift_left(first, last, n));
        }
    }
}    // namespace hpx::segmented
