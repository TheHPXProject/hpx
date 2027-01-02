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
#include <numeric>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    /// Copy a captured source chunk backward into a destination partition.
    HPX_CXX_EXPORT template <typename InputLocal, typename OutputLocal>
    struct captured_reverse_copy
      : algorithm<captured_reverse_copy<InputLocal, OutputLocal>, std::size_t>
    {
        using output_traits =
            hpx::traits::segmented_local_iterator_traits<OutputLocal>;
        using raw_output_iterator = typename output_traits::local_raw_iterator;
        using value_type =
            typename std::iterator_traits<InputLocal>::value_type;

        captured_reverse_copy()
          : algorithm<captured_reverse_copy<InputLocal, OutputLocal>,
                std::size_t>("captured_reverse_copy")
        {
        }

        template <typename ExPolicy>
        static std::size_t sequential(ExPolicy policy,
            std::vector<value_type> values, raw_output_iterator dest)
        {
            return invoke(HPX_MOVE(policy), HPX_MOVE(values), HPX_MOVE(dest),
                std::true_type{});
        }

        template <typename ExPolicy>
        static std::size_t parallel(ExPolicy policy,
            std::vector<value_type> values, raw_output_iterator dest)
        {
            return invoke(HPX_MOVE(policy), HPX_MOVE(values), HPX_MOVE(dest),
                std::false_type{});
        }

    private:
        template <typename ExPolicy, typename IsSeq>
        static std::size_t invoke(ExPolicy policy,
            std::vector<value_type> values, raw_output_iterator dest, IsSeq)
        {
            using raw_input_iterator =
                typename hpx::traits::segmented_local_iterator_traits<
                    InputLocal>::local_raw_iterator;
            constexpr bool const_input =
                std::is_const_v<std::remove_reference_t<typename std::
                        iterator_traits<raw_input_iterator>::reference>>;
            auto input = [&]() {
                if constexpr (const_input)
                    return values.crbegin();
                else
                    return values.rbegin();
            }();
            auto end = [&]() {
                if constexpr (const_input)
                    return values.crend();
                else
                    return values.rend();
            }();
            using local_result =
                util::in_out_result<decltype(input), raw_output_iterator>;
            copy<local_result>{}.call2(policy(hpx::execution::non_task),
                IsSeq{}, input, end, HPX_MOVE(dest));
            return values.size();
        }
    };

    /// Visit each pair of source and destination chunks in output order.
    /// Source chunks are visited from the end of the input range backward.
    template <typename SegIter, typename OutIter, typename F>
    OutIter for_each_reverse_copy_chunk(
        SegIter first, SegIter last, OutIter dest, F&& visit)
    {
        using input_traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using output_traits = hpx::traits::segmented_iterator_traits<OutIter>;
        using input_local = typename input_traits::local_iterator;
        using output_local = typename output_traits::local_iterator;

        auto const input_first_segment = input_traits::segment(first);
        auto output_segment = output_traits::segment(dest);
        output_local output = output_traits::local(dest);
        auto remaining = std::distance(first, last);

        while (remaining != 0)
        {
            SegIter source_previous = last;
            --source_previous;
            auto const input_segment = input_traits::segment(source_previous);
            input_local source_end = input_traits::local(source_previous);
            ++source_end;
            input_local const source_begin =
                input_segment == input_first_segment ?
                input_traits::local(first) :
                input_traits::begin(input_segment);

            auto output_end = output_traits::end(output_segment);
            while (output == output_end)
            {
                ++output_segment;
                output = output_traits::begin(output_segment);
                output_end = output_traits::end(output_segment);
            }

            auto count =
                (std::min) ((std::min) (std::distance(source_begin, source_end),
                                std::distance(output, output_end)),
                    remaining);
            HPX_ASSERT(count > 0);

            hpx::id_type const source_id = input_traits::get_id(input_segment);
            hpx::id_type const destination_id =
                output_traits::get_id(output_segment);
            bool const same_locality = get_partition_locality(source_id) ==
                get_partition_locality(destination_id);
            if (!same_locality)
            {
                using value_type =
                    typename std::iterator_traits<input_local>::value_type;
                count = (std::min) (count,
                    static_cast<decltype(count)>(
                        max_capture_batch_elements<value_type, value_type>()));
            }

            input_local chunk_begin = source_end;
            std::advance(chunk_begin, -count);
            visit(source_id, destination_id, same_locality, chunk_begin,
                source_end, output);

            std::advance(last, -count);
            std::advance(output, count);
            std::advance(dest, count);
            remaining -= count;
        }
        return dest;
    }

    /// Copy source chunks in reverse order to their destination partitions.
    template <typename ExPolicy, typename SegIter, typename OutIter>
    util::detail::algorithm_result_t<ExPolicy, OutIter> segmented_reverse_copy(
        ExPolicy const& policy, SegIter first, SegIter last, OutIter dest,
        std::true_type)
    {
        using input_traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using output_traits = hpx::traits::segmented_iterator_traits<OutIter>;
        using input_local = typename input_traits::local_iterator;
        using output_local = typename output_traits::local_iterator;
        using value_type =
            typename std::iterator_traits<input_local>::value_type;
        using result = util::detail::algorithm_result<ExPolicy, OutIter>;

        dest = for_each_reverse_copy_chunk(first, last, dest,
            [&](hpx::id_type const& source_id,
                hpx::id_type const& destination_id, bool same_locality,
                input_local chunk_begin, input_local chunk_end,
                output_local output) {
                if (same_locality)
                {
                    dispatch(destination_id,
                        reverse_copy<
                            util::in_out_result<input_local, output_local>>{},
                        policy, std::true_type{}, chunk_begin, chunk_end,
                        output);
                }
                else
                {
                    std::vector<indexed_partition_range<input_local>> ranges{
                        {0, {source_id, chunk_begin, chunk_end}}};
                    auto captured = get_capture_result<ExPolicy>(
                        capture_async<value_type, input_local>(
                            source_id, HPX_MOVE(ranges)));
                    dispatch(destination_id,
                        captured_reverse_copy<input_local, output_local>{},
                        policy, std::true_type{}, HPX_MOVE(captured.values),
                        output);
                }
            });
        return result::get(HPX_MOVE(dest));
    }

    /// Start independent destination chunks and wait for every started action.
    template <typename ExPolicy, typename SegIter, typename OutIter>
    util::detail::algorithm_result_t<ExPolicy, OutIter> segmented_reverse_copy(
        ExPolicy const& policy, SegIter first, SegIter last, OutIter dest,
        std::false_type)
    {
        using input_traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using output_traits = hpx::traits::segmented_iterator_traits<OutIter>;
        using input_local = typename input_traits::local_iterator;
        using output_local = typename output_traits::local_iterator;
        using value_type =
            typename std::iterator_traits<input_local>::value_type;
        using result = util::detail::algorithm_result<ExPolicy, OutIter>;

        std::vector<hpx::future<void>> segments;
        hpx::shared_future<void> captures = hpx::make_ready_future();
        hpx::detail::try_catch_exception_ptr(
            [&] {
                dest = for_each_reverse_copy_chunk(first, last, dest,
                    [&](hpx::id_type const& source_id,
                        hpx::id_type const& destination_id, bool same_locality,
                        input_local chunk_begin, input_local chunk_end,
                        output_local output) {
                        if (same_locality)
                        {
                            segments.emplace_back();
                            segments.back() = hpx::future<void>(dispatch_async(
                                destination_id,
                                reverse_copy<util::in_out_result<input_local,
                                    output_local>>{},
                                policy, std::false_type{}, chunk_begin,
                                chunk_end, output));
                        }
                        else
                        {
                            captures = captures.then([=](hpx::shared_future<
                                                         void>
                                                             previous) mutable
                                                         -> hpx::future<void> {
                                previous.get();
                                std::vector<
                                    indexed_partition_range<input_local>>
                                    ranges{{0,
                                        {source_id, chunk_begin, chunk_end}}};
                                return capture_async<value_type, input_local>(
                                    source_id, HPX_MOVE(ranges))
                                    .then([=](auto ready) mutable {
                                        auto captured =
                                            get_capture_result<ExPolicy>(
                                                HPX_MOVE(ready));
                                        return hpx::future<void>(dispatch_async(
                                            destination_id,
                                            captured_reverse_copy<input_local,
                                                output_local>{},
                                            policy, std::false_type{},
                                            HPX_MOVE(captured.values), output));
                                    });
                            });
                        }
                    });

                segments.emplace_back();
                segments.back() = captures.then(
                    hpx::launch::sync, [](auto done) { done.get(); });
            },
            [&](std::exception_ptr ep) {
                wait_for_started(segments);
                captures.wait();
                std::list<std::exception_ptr> errors;
                parallel::util::detail::handle_remote_exceptions<
                    ExPolicy>::call(ep, errors);
                if (!errors.empty())
                {
                    throw hpx::exception_list(HPX_MOVE(errors));
                }
                std::rethrow_exception(HPX_MOVE(ep));
            });
        return result::get(dataflow(
            [=](std::vector<hpx::future<void>>&& operations) mutable
                -> OutIter {
                (void) hpx::wait_all_nothrow(operations);
                std::list<std::exception_ptr> errors;
                parallel::util::detail::handle_remote_exceptions<
                    ExPolicy>::call(operations, errors);
                return HPX_MOVE(dest);
            },
            HPX_MOVE(segments)));
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Copy a segmented range in reverse order to a segmented destination.
    /// \param first The beginning of the source range.
    /// \param last The end of the source range.
    /// \param dest The beginning of the destination range.
    /// \returns The iterator past the last copied destination element.
    HPX_CXX_EXPORT template <typename SegIter, typename OutIter>
        requires(hpx::traits::is_iterator_v<SegIter> &&
            hpx::traits::is_segmented_iterator_v<SegIter> &&
            hpx::traits::is_iterator_v<OutIter> &&
            hpx::traits::is_segmented_iterator_v<OutIter>)
    OutIter hpx_invoke(
        hpx::reverse_copy_t, SegIter first, SegIter last, OutIter dest)
    {
        static_assert(std::bidirectional_iterator<SegIter>,
            "Requires at least bidirectional iterator.");
        if (first == last)
        {
            return dest;
        }
        return hpx::parallel::detail::segmented_reverse_copy(
            hpx::execution::seq, first, last, dest, std::true_type{});
    }

    /// Copy a segmented range in reverse order using an execution policy.
    /// \param policy The policy used for the partition copies.
    /// \param first The beginning of the source range.
    /// \param last The end of the source range.
    /// \param dest The beginning of the destination range.
    /// \returns The destination end iterator, or a future to it for a task
    ///          policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter,
        typename OutIter>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            hpx::segmented_iterator<OutIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, OutIter>
    hpx_invoke(hpx::reverse_copy_t, ExPolicy&& policy, SegIter first,
        SegIter last, OutIter dest)
    {
        static_assert(std::bidirectional_iterator<SegIter>,
            "Requires at least bidirectional iterator.");
        using result =
            hpx::parallel::util::detail::algorithm_result<ExPolicy, OutIter>;
        if constexpr (hpx::is_sequenced_execution_policy_v<ExPolicy> &&
            hpx::is_async_execution_policy_v<ExPolicy>)
        {
            if (first == last)
            {
                return result::get(HPX_MOVE(dest));
            }
            return hpx::async([policy = HPX_FORWARD(ExPolicy, policy), first,
                                  last, dest]() mutable {
                return hpx::parallel::detail::segmented_reverse_copy(
                    policy(hpx::execution::non_task), first, last, dest,
                    std::true_type{});
            });
        }
        else
        {
            if (first == last)
            {
                return result::get(HPX_MOVE(dest));
            }
            using is_seq = typename hpx::is_sequenced_execution_policy<
                std::decay_t<ExPolicy>>::type;
            return hpx::parallel::detail::segmented_reverse_copy(
                HPX_FORWARD(ExPolicy, policy), first, last, dest, is_seq{});
        }
    }
}    // namespace hpx::segmented
