//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/transfer.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    template <typename ExPolicy, typename SegIter, typename Size>
    SegIter segmented_shift_right(
        ExPolicy const& policy, SegIter first, SegIter last, Size n)
    {
        using traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using local_iterator = typename traits::local_iterator;
        using value_type = typename std::iterator_traits<SegIter>::value_type;
        using difference_type =
            typename std::iterator_traits<SegIter>::difference_type;
        using local_difference_type =
            typename std::iterator_traits<local_iterator>::difference_type;
        using is_seq = typename hpx::is_sequenced_execution_policy<
            std::decay_t<ExPolicy>>::type;

        auto const distance = std::distance(first, last);
        if (std::cmp_less_equal(+n, 0))
        {
            return first;
        }
        if (std::cmp_greater_equal(+n, distance))
        {
            return last;
        }

        auto const offset = static_cast<difference_type>(n);
        SegIter result = std::next(first, offset);
        SegIter source_end = std::prev(last, offset);
        SegIter destination_end = last;
        std::size_t remaining = static_cast<std::size_t>(distance - offset);

        // Each source chunk is fully captured before its destination is
        // written. Descending order keeps later source chunks untouched.
        while (remaining != 0)
        {
            auto const source_segment = traits::segment(std::prev(source_end));
            auto const destination_segment =
                traits::segment(std::prev(destination_end));
            local_iterator source_local_end =
                traits::local(std::prev(source_end));
            local_iterator destination_local_end =
                traits::local(std::prev(destination_end));
            ++source_local_end;
            ++destination_local_end;

            std::size_t const source_available = static_cast<std::size_t>(
                std::distance(traits::begin(source_segment), source_local_end));
            std::size_t const destination_available =
                static_cast<std::size_t>(std::distance(
                    traits::begin(destination_segment), destination_local_end));
            std::size_t const count =
                (std::min) ({(std::min) (remaining, source_available),
                    destination_available,
                    max_capture_batch_elements<value_type, value_type>()});
            HPX_ASSERT(count != 0);
            auto const local_count = static_cast<local_difference_type>(count);
            local_iterator source_local_begin =
                std::prev(source_local_end, local_count);
            local_iterator destination_local_begin =
                std::prev(destination_local_end, local_count);

            hpx::id_type const source_id = traits::get_id(source_segment);
            hpx::id_type const destination_id =
                traits::get_id(destination_segment);
            std::vector<indexed_partition_range<local_iterator>> ranges{
                {0, {source_id, source_local_begin, source_local_end}}};
            auto captured = get_capture_result<ExPolicy>(
                capture_move_async<value_type, local_iterator>(
                    source_id, HPX_MOVE(ranges)));
            dispatch(destination_id,
                captured_move<local_iterator, local_iterator>{}, policy,
                is_seq{}, HPX_MOVE(captured.values), destination_local_begin);

            std::advance(source_end, -static_cast<difference_type>(count));
            std::advance(destination_end, -static_cast<difference_type>(count));
            remaining -= count;
        }

        return result;
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Shift a segmented range right by \a n positions.
    /// \param first The beginning of the range.
    /// \param last The end of the range.
    /// \param n The number of positions to shift.
    /// \returns The beginning of the resulting range.
    HPX_CXX_EXPORT template <typename SegIter, typename Size>
        requires(hpx::segmented_iterator<SegIter> &&
            std::bidirectional_iterator<SegIter> && std::is_integral_v<Size>)
    SegIter hpx_invoke(hpx::shift_right_t, SegIter first, SegIter last, Size n)
    {
        return hpx::parallel::detail::segmented_shift_right(
            hpx::execution::seq, first, last, n);
    }

    /// Shift a segmented range right with the given execution policy.
    /// Chunks complete in descending order to preserve overlapping values;
    /// a parallel policy can parallelize work within each chunk.
    /// This overload accepts policies without a scheduler executor.
    /// \param policy The execution policy used for the shifted chunks.
    /// \param first The beginning of the range.
    /// \param last The end of the range.
    /// \param n The number of positions to shift.
    /// \returns The beginning of the resulting range, or a future to it
    ///          for a task policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter, typename Size>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            std::bidirectional_iterator<SegIter> && std::is_integral_v<Size>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, SegIter>
    hpx_invoke(hpx::shift_right_t, ExPolicy&& policy, SegIter first,
        SegIter last, Size n)
    {
        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            return hpx::async([policy = HPX_FORWARD(ExPolicy, policy), first,
                                  last, n]() mutable {
                return hpx::parallel::detail::segmented_shift_right(
                    policy(hpx::execution::non_task), first, last, n);
            });
        }
        else
        {
            return hpx::parallel::detail::segmented_shift_right(
                policy, first, last, n);
        }
    }
}    // namespace hpx::segmented
