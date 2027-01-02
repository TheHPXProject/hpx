//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/algorithms.hpp>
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

    /// Exchange one pair of partition-local chunks. Capture both remote
    /// values before either destination is modified.
    template <typename ExPolicy, typename Local1, typename Local2>
    void swap_segment_chunks(hpx::id_type const& id1, Local1 first1,
        Local1 last1, hpx::id_type const& id2, Local2 first2)
    {
        using value1 = typename std::iterator_traits<Local1>::value_type;
        using value2 = typename std::iterator_traits<Local2>::value_type;
        using forced_seq = std::true_type;

        if (get_partition_locality(id1) == get_partition_locality(id2))
        {
            dispatch(id1, swap_ranges<Local2>{}, hpx::execution::seq,
                forced_seq{}, first1, last1, first2);
            return;
        }

        Local2 last2 = first2;
        std::advance(last2, std::distance(first1, last1));
        std::vector<indexed_partition_range<Local1>> ranges1{
            {0, {id1, first1, last1}}};
        std::vector<indexed_partition_range<Local2>> ranges2{
            {0, {id2, first2, last2}}};
        auto first_capture =
            capture_async<value1, Local1>(id1, HPX_MOVE(ranges1));
        auto second_capture = hpx::detail::try_catch_exception_ptr(
            [&] {
                return capture_async<value2, Local2>(id2, HPX_MOVE(ranges2));
            },
            [&](std::exception_ptr ep)
                -> hpx::future<collected_partition_values<value2>> {
                first_capture.wait();
                std::rethrow_exception(HPX_MOVE(ep));
            });
        auto values = get_capture_results<ExPolicy>(
            HPX_MOVE(first_capture), HPX_MOVE(second_capture));

        // Apply the same iter_swap customization as the local path before
        // writing the exchanged values back to their owning partitions.
        hpx::detail::try_catch_exception_ptr(
            [&] {
                std::ranges::swap_ranges(
                    values.first.values, values.second.values);
            },
            [](std::exception_ptr ep) {
                using policy_type =
                    decltype(hpx::execution::experimental::to_non_task(
                        std::declval<ExPolicy>()));
                hpx::parallel::detail::handle_exception<policy_type,
                    void>::call(ep);
            });
        dispatch(id1, captured_copy<Local1, Local1>{}, hpx::execution::seq,
            forced_seq{}, HPX_MOVE(values.first.values), first1);
        dispatch(id2, captured_copy<Local2, Local2>{}, hpx::execution::seq,
            forced_seq{}, HPX_MOVE(values.second.values), first2);
    }

    /// Split both segmented ranges at partition boundaries and exchange the
    /// resulting chunks. Parallel policies overlap up to four exchanges,
    /// except for packed bool storage, which is serialized.
    template <typename ExPolicy, typename SegIter1, typename SegIter2>
    util::detail::algorithm_result_t<ExPolicy,
        util::in_in_result<SegIter1, SegIter2>>
    segmented_swap_ranges(ExPolicy const&, SegIter1 first1, SegIter2 first2,
        std::size_t remaining)
    {
        using traits1 = hpx::traits::segmented_iterator_traits<SegIter1>;
        using traits2 = hpx::traits::segmented_iterator_traits<SegIter2>;
        using local1 = typename traits1::local_iterator;
        using local2 = typename traits2::local_iterator;
        using value1 = typename std::iterator_traits<local1>::value_type;
        using value2 = typename std::iterator_traits<local2>::value_type;
        // Different vector<bool> elements may share one storage word.
        constexpr std::size_t max_parallel_operations =
            std::is_same_v<value1, bool> || std::is_same_v<value2, bool> ? 1 :
                                                                           4;
        using result_type = util::in_in_result<SegIter1, SegIter2>;
        using result = util::detail::algorithm_result<ExPolicy, result_type>;

        if (remaining == 0)
        {
            return result::get(result_type{HPX_MOVE(first1), HPX_MOVE(first2)});
        }

        if constexpr (hpx::is_sequenced_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            hpx::is_async_execution_policy_v<ExPolicy>)
        {
            // Keep a task policy asynchronous without overlapping its chunks.
            return result::get(hpx::async(
                [first1, first2, remaining]() mutable -> result_type {
                    return segmented_swap_ranges(
                        hpx::execution::seq, first1, first2, remaining);
                }));
        }

        auto sit1 = traits1::segment(first1);
        auto sit2 = traits2::segment(first2);
        local1 input1 = traits1::local(first1);
        local2 input2 = traits2::local(first2);
        // Each chain runs one exchange at a time, limiting the number of
        // simultaneously captured buffers even for very large ranges.
        std::vector<hpx::shared_future<void>> operations;
        operations.reserve(max_parallel_operations);
        for (std::size_t i = 0; i != max_parallel_operations; ++i)
        {
            operations.push_back(hpx::make_ready_future());
        }
        std::size_t next_operation = 0;
        hpx::future<result_type> completion;

        hpx::detail::try_catch_exception_ptr(
            [&] {
                while (remaining != 0)
                {
                    local1 end1 = traits1::end(sit1);
                    while (input1 == end1)
                    {
                        ++sit1;
                        input1 = traits1::begin(sit1);
                        end1 = traits1::end(sit1);
                    }

                    local2 end2 = traits2::end(sit2);
                    while (input2 == end2)
                    {
                        ++sit2;
                        input2 = traits2::begin(sit2);
                        end2 = traits2::end(sit2);
                    }

                    std::size_t count = (std::min) ({remaining,
                        static_cast<std::size_t>(std::distance(input1, end1)),
                        static_cast<std::size_t>(std::distance(input2, end2)),
                        (std::min) ((std::max) (max_capture_batch_elements<
                                                    value1, value2>() /
                                            2,
                                        std::size_t{1}),
                            std::size_t{1024 * 1024})});
                    HPX_ASSERT(count != 0);
                    local1 chunk_end1 = input1;
                    std::advance(chunk_end1, count);
                    hpx::id_type id1 = traits1::get_id(sit1);
                    hpx::id_type id2 = traits2::get_id(sit2);

                    if constexpr (hpx::is_sequenced_execution_policy_v<
                                      std::decay_t<ExPolicy>> &&
                        !hpx::is_async_execution_policy_v<ExPolicy>)
                    {
                        swap_segment_chunks<ExPolicy>(
                            id1, input1, chunk_end1, id2, input2);
                    }
                    else
                    {
                        auto& chain = operations[next_operation++ %
                            max_parallel_operations];
                        chain =
                            chain.then([id1, id2, input1, chunk_end1, input2](
                                           hpx::shared_future<void> previous) {
                                previous.get();
                                swap_segment_chunks<ExPolicy>(
                                    id1, input1, chunk_end1, id2, input2);
                            });
                    }

                    input1 = chunk_end1;
                    std::advance(input2, count);
                    std::advance(first1, count);
                    std::advance(first2, count);
                    remaining -= count;
                }

                if constexpr (!(hpx::is_sequenced_execution_policy_v<
                                    std::decay_t<ExPolicy>> &&
                                  !hpx::is_async_execution_policy_v<ExPolicy>) )
                {
                    // Retain the originals until dataflow setup succeeds. If
                    // setup throws, the cleanup handler can still wait for
                    // every exchange already in flight.
                    auto dependencies = operations;
                    completion = hpx::dataflow(
                        [first1, first2](std::vector<hpx::shared_future<void>>&&
                                ready) mutable {
                            (void) hpx::wait_all_nothrow(ready);
                            std::list<std::exception_ptr> errors;
                            util::detail::handle_remote_exceptions<
                                ExPolicy>::call(ready, errors);
                            return result_type{
                                HPX_MOVE(first1), HPX_MOVE(first2)};
                        },
                        HPX_MOVE(dependencies));
                }
            },
            [&](std::exception_ptr ep) {
                wait_for_started(operations);
                std::rethrow_exception(HPX_MOVE(ep));
            });

        if constexpr (hpx::is_sequenced_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            !hpx::is_async_execution_policy_v<ExPolicy>)
        {
            return result::get(result_type{HPX_MOVE(first1), HPX_MOVE(first2)});
        }
        else
        {
            return result::get(HPX_MOVE(completion));
        }
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Swap a segmented range with an equally long second range.
    /// \param first1 First element of the first range.
    /// \param last1 End of the first range.
    /// \param first2 First element of the second range.
    /// \returns The iterator past the last swapped element of the second range.
    HPX_CXX_EXPORT template <typename SegIter1, typename SegIter2>
        requires(hpx::segmented_iterator<SegIter1> &&
            hpx::segmented_iterator<SegIter2>)
    SegIter2 hpx_invoke(
        hpx::swap_ranges_t, SegIter1 first1, SegIter1 last1, SegIter2 first2)
    {
        auto swapped = hpx::parallel::detail::segmented_swap_ranges(
            hpx::execution::seq, first1, first2,
            static_cast<std::size_t>(std::distance(first1, last1)));
        return HPX_MOVE(swapped.in2);
    }

    /// Swap a segmented range with an equally long second range.
    /// \param policy Execution policy used for the swap.
    /// \param first1 First element of the first range.
    /// \param last1 End of the first range.
    /// \param first2 First element of the second range.
    /// \returns The iterator past the swapped elements of the second range,
    ///          or a future holding it.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter1,
        typename SegIter2>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter1> &&
            hpx::segmented_iterator<SegIter2>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, SegIter2>
    hpx_invoke(hpx::swap_ranges_t, ExPolicy&& policy, SegIter1 first1,
        SegIter1 last1, SegIter2 first2)
    {
        return hpx::parallel::util::get_in2_element(
            hpx::parallel::detail::segmented_swap_ranges(
                HPX_FORWARD(ExPolicy, policy), first1, first2,
                static_cast<std::size_t>(std::distance(first1, last1))));
    }

    /// Swap up to the end of the shorter segmented range.
    /// \param first1 First element of the first range.
    /// \param last1 End of the first range.
    /// \param first2 First element of the second range.
    /// \param last2 End of the second range.
    /// \returns Iterators past the swapped elements in both ranges.
    HPX_CXX_EXPORT template <typename SegIter1, typename SegIter2>
        requires(hpx::segmented_iterator<SegIter1> &&
            hpx::segmented_iterator<SegIter2>)
    hpx::parallel::util::in_in_result<SegIter1, SegIter2> hpx_invoke(
        hpx::ranges::swap_ranges_t, SegIter1 first1, SegIter1 last1,
        SegIter2 first2, SegIter2 last2)
    {
        auto const count = (std::min) (std::distance(first1, last1),
            std::distance(first2, last2));
        return hpx::parallel::detail::segmented_swap_ranges(hpx::execution::seq,
            first1, first2, static_cast<std::size_t>(count));
    }

    /// Swap up to the end of the shorter segmented range.
    /// \param policy Execution policy used for the swap.
    /// \param first1 First element of the first range.
    /// \param last1 End of the first range.
    /// \param first2 First element of the second range.
    /// \param last2 End of the second range.
    /// \returns End iterators or a future holding them.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter1,
        typename SegIter2>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter1> &&
            hpx::segmented_iterator<SegIter2>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        hpx::parallel::util::in_in_result<SegIter1, SegIter2>>
    hpx_invoke(hpx::ranges::swap_ranges_t, ExPolicy&& policy, SegIter1 first1,
        SegIter1 last1, SegIter2 first2, SegIter2 last2)
    {
        auto const count = (std::min) (std::distance(first1, last1),
            std::distance(first2, last2));
        return hpx::parallel::detail::segmented_swap_ranges(
            HPX_FORWARD(ExPolicy, policy), first1, first2,
            static_cast<std::size_t>(count));
    }
}    // namespace hpx::segmented
