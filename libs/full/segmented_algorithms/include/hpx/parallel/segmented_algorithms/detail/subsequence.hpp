//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    // The owner of each block of candidate starts compares its range, including
    // the following pattern length minus one elements. The extra elements
    // may span several partitions. They never introduce a new candidate.
    template <bool Last>
    struct subsequence_block
      : algorithm<subsequence_block<Last>, std::ptrdiff_t>
    {
        constexpr subsequence_block() noexcept
          : algorithm<subsequence_block, std::ptrdiff_t>("subsequence_block")
        {
        }

        template <typename Policy, typename Range, typename Needle,
            typename Pred>
        static std::ptrdiff_t sequential(
            Policy policy, Range input, Needle pattern, Pred pred)
        {
            using collector = range_collector<Policy,
                hpx::is_sequenced_execution_policy<Policy>>;
            using iter = decltype(input.front().first);
            using needle_iter = decltype(pattern.front().first);
            auto needles = collector::template collect_range<
                std::iter_value_t<needle_iter>>(HPX_MOVE(pattern));

            auto compare = [&](auto first, auto last) -> std::ptrdiff_t {
                auto found = [&] {
                    if constexpr (Last)
                        return hpx::find_end(policy, first, last,
                            needles.cbegin(), needles.cend(), pred);
                    else
                        return hpx::search(policy, first, last,
                            needles.cbegin(), needles.cend(), pred);
                }();
                return found == last ? -1 : std::distance(first, found);
            };

            if (input.size() == 1)
            {
                using traits =
                    hpx::traits::segmented_local_iterator_traits<iter>;
                return compare(traits::local(input.front().first),
                    traits::local(input.front().last));
            }
            auto values =
                collector::template collect_range<std::iter_value_t<iter>>(
                    HPX_MOVE(input));
            return compare(values.cbegin(), values.cend());
        }

        template <typename Policy, typename Range, typename Needle,
            typename Pred>
        static std::ptrdiff_t parallel(
            Policy policy, Range input, Needle pattern, Pred pred)
        {
            return sequential(HPX_MOVE(policy), HPX_MOVE(input),
                HPX_MOVE(pattern), HPX_MOVE(pred));
        }
    };

    template <bool Last, typename Policy, typename Iter, typename Needle,
        typename Pred>
    auto segmented_subsequence(Policy policy, Iter first, Iter last,
        Needle s_first, Needle s_last, Pred pred)
    {
        using result = util::detail::algorithm_result<Policy, Iter>;
        using dif = std::iter_difference_t<Iter>;
        if (s_first == s_last)
            return result::get(Last ? Iter(last) : Iter(first));

        auto run = [=, pred = HPX_MOVE(pred)]() mutable -> Iter {
            auto const length = std::distance(s_first, s_last);
            auto const size = std::distance(first, last);
            if (length > size)
                return last;

            auto sync = hpx::execution::experimental::to_non_task(policy);
            using is_seq = hpx::is_sequenced_execution_policy<Policy>;
            auto const pattern = make_partition_ranges(s_first, s_last);
            auto const candidates = make_partition_ranges(
                first, std::next(first, size - static_cast<dif>(length) + 1));
            constexpr dif limit = static_cast<dif>(
                max_capture_batch_elements<std::iter_value_t<Iter>,
                    std::iter_value_t<Needle>>());
            constexpr std::size_t window = is_seq::value ? 1 : 8;
            std::vector<hpx::future<std::ptrdiff_t>> pending;
            std::vector<Iter> starts;
            pending.reserve(window);
            starts.reserve(window);
            auto next = Last ?
                std::next(first, size - static_cast<dif>(length) + 1) :
                first;
            Iter found = last;
            auto join = [&] {
                wait_for_started(pending);
                auto offsets =
                    get_capture_results<Policy>(std::exchange(pending, {}));
                for (std::size_t i = 0; i != offsets.size(); ++i)
                    if (offsets[i] >= 0)
                    {
                        found = std::next(starts[i], offsets[i]);
                        break;
                    }
                starts.clear();
                pending.reserve(window);
            };

            hpx::detail::try_catch_exception_ptr(
                [&] {
                    for (std::size_t i = 0;
                        i != candidates.size() && found == last; ++i)
                    {
                        auto const& range =
                            candidates[Last ? candidates.size() - 1 - i : i];
                        auto remaining = std::distance(range.first, range.last);
                        while (remaining != 0 && found == last)
                        {
                            auto const count = (std::min) (remaining, limit);
                            Iter begin = Last ? std::prev(next, count) : next;
                            next = Last ? begin : std::next(begin, count);
                            auto input = make_partition_ranges(
                                begin, std::next(begin, count + (length - 1)));
                            starts.push_back(begin);
                            pending.emplace_back(
                                dispatch_async(range.partition_id,
                                    subsequence_block<Last>{}, sync, is_seq{},
                                    HPX_MOVE(input), pattern, pred));
                            remaining -= count;
                            if (pending.size() == window)
                                join();
                        }
                    }
                    if (!pending.empty())
                        join();
                },
                [&](std::exception_ptr e) {
                    wait_for_started(pending);
                    std::rethrow_exception(e);
                });
            return found;
        };
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            return result::get(hpx::parallel::execution::async_execute(
                policy.executor(), HPX_MOVE(run)));
        else
            return result::get(run());
    }
}    // namespace hpx::parallel::detail
