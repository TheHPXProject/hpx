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
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <list>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    /// Reverse one pair of chunks on the same locality. The chunks are
    /// disjoint, including when both lie in the same partition.
    template <typename LocalIter>
    struct reverse_segment_chunks
      : algorithm<reverse_segment_chunks<LocalIter>, std::size_t>
    {
        using traits = hpx::traits::segmented_local_iterator_traits<LocalIter>;
        using raw_iterator = typename traits::local_raw_iterator;

        reverse_segment_chunks()
          : algorithm<reverse_segment_chunks<LocalIter>, std::size_t>(
                "reverse_segment_chunks")
        {
        }

        template <typename ExPolicy>
        static std::size_t sequential(ExPolicy, raw_iterator left,
            raw_iterator left_end, raw_iterator right_end)
        {
            std::size_t const count =
                static_cast<std::size_t>(std::distance(left, left_end));
            std::swap_ranges(
                left, left_end, std::make_reverse_iterator(right_end));
            return count;
        }

        template <typename ExPolicy>
        static std::size_t parallel(ExPolicy policy, raw_iterator left,
            raw_iterator left_end, raw_iterator right_end)
        {
            return sequential(HPX_MOVE(policy), left, left_end, right_end);
        }
    };

    /// Exchange a symmetric pair. Both remote reads finish before either
    /// write starts, so neither write can overwrite the other's source.
    template <typename ExPolicy, typename LocalIter>
    void reverse_segment_pair(hpx::id_type const& left_id, LocalIter left,
        LocalIter left_end, hpx::id_type const& right_id, LocalIter right)
    {
        using value_type = typename std::iterator_traits<LocalIter>::value_type;
        std::size_t const count =
            static_cast<std::size_t>(std::distance(left, left_end));
        LocalIter right_end = right;
        std::advance(right_end, count);

        if (get_partition_locality(left_id) == get_partition_locality(right_id))
        {
            dispatch(left_id, reverse_segment_chunks<LocalIter>{},
                hpx::execution::seq, std::true_type{}, left, left_end,
                right_end);
            return;
        }

        std::vector<indexed_partition_range<LocalIter>> left_ranges{
            {0, {left_id, left, left_end}}};
        std::vector<indexed_partition_range<LocalIter>> right_ranges{
            {0, {right_id, right, right_end}}};
        auto left_capture = capture_async<value_type, LocalIter>(
            left_id, HPX_MOVE(left_ranges));
        auto right_capture = hpx::detail::try_catch_exception_ptr(
            [&] {
                return capture_async<value_type, LocalIter>(
                    right_id, HPX_MOVE(right_ranges));
            },
            [&](std::exception_ptr ep)
                -> hpx::future<collected_partition_values<value_type>> {
                left_capture.wait();
                std::rethrow_exception(HPX_MOVE(ep));
            });
        auto captured = get_capture_results<ExPolicy>(
            HPX_MOVE(left_capture), HPX_MOVE(right_capture));

        // Exchange values through iter_swap, including an ADL swap supplied
        // by the value type, before writing either partition back.
        std::swap_ranges(captured.first.values.begin(),
            captured.first.values.end(), captured.second.values.rbegin());
        dispatch(left_id, captured_copy<LocalIter, LocalIter>{},
            hpx::execution::seq, std::true_type{},
            HPX_MOVE(captured.first.values), left);
        dispatch(right_id, captured_copy<LocalIter, LocalIter>{},
            hpx::execution::seq, std::true_type{},
            HPX_MOVE(captured.second.values), right);
    }

    /// Reverse a segmented range by pairing chunks from its two ends. At
    /// most four chunk exchanges and their bounded capture buffers are live.
    /// Shared-storage output elements are exchanged one chunk at a time.
    template <typename ExPolicy, typename SegIter>
    void segmented_reverse(ExPolicy const& policy, SegIter first, SegIter last)
    {
        using traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using local_iterator = typename traits::local_iterator;
        using value_type =
            typename std::iterator_traits<local_iterator>::value_type;
        constexpr std::size_t max_pending =
            has_shared_elements_v<local_iterator> ||
                std::is_same_v<value_type, bool> ?
            1 :
            4;

        std::size_t remaining =
            static_cast<std::size_t>(std::distance(first, last)) / 2;
        if (remaining == 0)
            return;

        auto left_segment = traits::segment(first);
        local_iterator left = traits::local(first);
        std::vector<hpx::future<void>> pending;
        pending.reserve(max_pending);

        auto wait_pending = [&] {
            if (pending.empty())
                return;

            (void) hpx::wait_all_nothrow(pending);
            std::list<std::exception_ptr> errors;
            util::detail::handle_remote_exceptions<ExPolicy>::call(
                pending, errors);
            pending.clear();
        };

        hpx::detail::try_catch_exception_ptr(
            [&] {
                while (remaining != 0)
                {
                    local_iterator left_end = traits::end(left_segment);
                    while (left == left_end)
                    {
                        ++left_segment;
                        left = traits::begin(left_segment);
                        left_end = traits::end(left_segment);
                    }

                    SegIter right_previous = last;
                    --right_previous;
                    auto const right_segment = traits::segment(right_previous);
                    local_iterator right_end = traits::local(right_previous);
                    ++right_end;
                    local_iterator const right_begin =
                        traits::begin(right_segment);

                    std::size_t const count = (std::min) ({remaining,
                        static_cast<std::size_t>(std::distance(left, left_end)),
                        static_cast<std::size_t>(
                            std::distance(right_begin, right_end)),
                        (std::max) (std::size_t{1},
                            (std::min) (max_capture_batch_elements<value_type,
                                            value_type>() /
                                    2,
                                std::size_t{1024 * 1024}))});
                    HPX_ASSERT(count != 0);
                    local_iterator left_chunk_end = left;
                    std::advance(left_chunk_end, count);
                    local_iterator right_chunk_begin = right_end;
                    std::advance(
                        right_chunk_begin, -static_cast<std::ptrdiff_t>(count));
                    hpx::id_type const left_id = traits::get_id(left_segment);
                    hpx::id_type const right_id = traits::get_id(right_segment);

                    if constexpr (hpx::is_sequenced_execution_policy_v<
                                      ExPolicy>)
                    {
                        reverse_segment_pair<ExPolicy>(left_id, left,
                            left_chunk_end, right_id, right_chunk_begin);
                    }
                    else
                    {
                        pending.push_back(hpx::async(policy.executor(),
                            [left_id, left, left_chunk_end, right_id,
                                right_chunk_begin] {
                                reverse_segment_pair<ExPolicy>(left_id, left,
                                    left_chunk_end, right_id,
                                    right_chunk_begin);
                            }));
                        if (pending.size() == max_pending)
                            wait_pending();
                    }

                    left = left_chunk_end;
                    std::advance(last, -static_cast<std::ptrdiff_t>(count));
                    remaining -= count;
                }
                wait_pending();
            },
            [&](std::exception_ptr ep) {
                wait_for_started(pending);
                std::list<std::exception_ptr> errors;
                util::detail::handle_remote_exceptions<
                    std::decay_t<ExPolicy>>::call(ep, errors);
                if (!errors.empty())
                    throw hpx::exception_list(HPX_MOVE(errors));
                std::rethrow_exception(HPX_MOVE(ep));
            });
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Reverse the elements of a distributed range in place.
    /// \param first The first element to reverse.
    /// \param last The element after the last element to reverse.
    HPX_CXX_EXPORT template <typename SegIter>
        requires hpx::segmented_iterator<SegIter>
    void hpx_invoke(hpx::reverse_t, SegIter first, SegIter last)
    {
        static_assert(std::bidirectional_iterator<SegIter>,
            "Requires at least bidirectional iterator.");
        hpx::parallel::detail::segmented_reverse(
            hpx::execution::seq, first, last);
    }

    /// Reverse the elements of a distributed range using an execution policy.
    /// \param policy The policy used for the partition exchanges.
    /// \param first The first element to reverse.
    /// \param last The element after the last element to reverse.
    /// \returns A future for a task policy; otherwise returns void.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, void> hpx_invoke(
        hpx::reverse_t, ExPolicy&& policy, SegIter first, SegIter last)
    {
        static_assert(std::bidirectional_iterator<SegIter>,
            "Requires at least bidirectional iterator.");
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            auto executor = policy.executor();
            return hpx::async(executor,
                [policy = HPX_FORWARD(ExPolicy, policy), first,
                    last]() mutable {
                    hpx::parallel::detail::segmented_reverse(
                        policy(hpx::execution::non_task), first, last);
                });
        }
        else if constexpr (hpx::is_rebound_execution_policy_v<ExPolicy>)
        {
            auto executor = policy.executor();
            return hpx::async(executor,
                [policy = HPX_FORWARD(ExPolicy, policy), first,
                    last]() mutable {
                    hpx::parallel::detail::segmented_reverse(
                        policy, first, last);
                })
                .get();
        }
        else
        {
            hpx::parallel::detail::segmented_reverse(
                HPX_FORWARD(ExPolicy, policy), first, last);
        }
    }
}    // namespace hpx::segmented
