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
#include <map>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    // A partition owner fetches the pattern once. It searches its interior
    // in place; only candidate matches straddling its end need a buffer.
    template <bool Last>
    struct subsequence_partition
      : algorithm<subsequence_partition<Last>, std::ptrdiff_t>
    {
        constexpr subsequence_partition() noexcept
          : algorithm<subsequence_partition, std::ptrdiff_t>(
                "subsequence_partition")
        {
        }

        template <typename Policy, typename Range, typename Ranges,
            typename Needle, typename Pred>
        static std::ptrdiff_t sequential(Policy policy, Range const& input,
            Ranges border, Needle pattern, Pred pred, std::ptrdiff_t block_size)
        {
            using collector = range_collector<Policy,
                hpx::is_sequenced_execution_policy<Policy>>;
            using iter = decltype(input.first);
            using needle_iter = decltype(pattern.front().first);
            using traits = hpx::traits::segmented_local_iterator_traits<iter>;
            auto needles = collector::template collect_range<
                std::iter_value_t<needle_iter>>(HPX_MOVE(pattern));
            auto const length = static_cast<std::ptrdiff_t>(needles.size());

            auto compare = [&](auto first, auto last) -> std::ptrdiff_t {
                auto const candidates = std::distance(first, last) - length + 1;
                for (std::ptrdiff_t done = 0; done < candidates;)
                {
                    auto count = (std::min) (block_size, candidates - done);
                    auto offset = Last ? candidates - done - count : done;
                    auto begin = std::next(first, offset);
                    auto end = std::next(begin, count + (length - 1));
                    auto found = [&] {
                        if constexpr (Last)
                            return hpx::find_end(policy, begin, end,
                                needles.cbegin(), needles.cend(), pred);
                        else
                            return hpx::search(policy, begin, end,
                                needles.cbegin(), needles.cend(), pred);
                    }();
                    if (found != end)
                        return std::distance(first, found);
                    done += count;
                }
                return -1;
            };
            auto interior = [&] {
                return compare(
                    traits::local(input.first), traits::local(input.last));
            };
            auto crossing = [&]() -> std::ptrdiff_t {
                if (border.empty())
                    return -1;
                auto values =
                    collector::template collect_range<std::iter_value_t<iter>>(
                        HPX_MOVE(border));
                auto const found = compare(values.cbegin(), values.cend());
                auto const size = std::distance(input.first, input.last);
                return found < 0 ?
                    -1 :
                    (std::max) (std::ptrdiff_t{0}, size - length + 1) + found;
            };
            if constexpr (Last)
            {
                auto const found = crossing();
                return found < 0 ? interior() : found;
            }
            else
            {
                auto const found = interior();
                return found < 0 ? crossing() : found;
            }
        }

        template <typename Policy, typename... Args>
        static std::ptrdiff_t parallel(Policy policy, Args&&... args)
        {
            return sequential(HPX_MOVE(policy), HPX_FORWARD(Args, args)...);
        }
    };

    template <bool Last, typename Policy, typename Iter, typename Needle,
        typename Pred>
    auto segmented_subsequence(Policy policy, Iter first, Iter last,
        Needle s_first, Needle s_last, Pred pred,
        std::ptrdiff_t block_size = static_cast<std::ptrdiff_t>(
            max_capture_batch_elements<std::iter_value_t<Iter>,
                std::iter_value_t<Needle>>()))
    {
        using result = util::detail::algorithm_result<Policy, Iter>;
        if (s_first == s_last)
            return result::get(Last ? Iter(last) : Iter(first));
        auto run = [=, pred = HPX_MOVE(pred)]() mutable -> Iter {
            using diff = std::iter_difference_t<Iter>;
            auto const length = std::distance(s_first, s_last);
            auto const size = std::distance(first, last);
            if (length > size)
                return last;
            auto sync = hpx::execution::experimental::to_non_task(policy);
            using is_seq = hpx::is_sequenced_execution_policy<Policy>;
            std::vector<hpx::future<diff>> pending;
            auto consume = [&]() -> Iter {
                auto const pattern = make_partition_ranges(s_first, s_last);
                auto const partitions = make_partition_ranges(first, last);
                std::vector<diff> offsets;
                offsets.reserve(partitions.size());
                diff next = 0;
                for (auto const& part : partitions)
                {
                    offsets.push_back(next);
                    next += std::distance(part.first, part.last);
                }
                auto visit = [&](std::size_t i) -> diff {
                    auto const& part = partitions[i];
                    auto const base = offsets[i];
                    auto const part_size = std::distance(part.first, part.last);
                    auto const end = base + part_size;
                    auto const interior =
                        (std::max) (diff{0}, part_size - length + 1);
                    auto const extra = (std::min) (size - end, length - 1);
                    using ranges = std::decay_t<decltype(partitions)>;
                    ranges border;
                    if (extra > 0 && part_size + extra >= length)
                        border = make_partition_ranges(
                            std::next(first, base + interior),
                            std::next(first, end + extra));
                    auto pos = dispatch(part.partition_id,
                        subsequence_partition<Last>{}, sync, is_seq{}, part,
                        HPX_MOVE(border), pattern, pred, block_size);
                    return pos < 0 ? -1 : base + pos;
                };
                if constexpr (is_seq::value)
                {
                    for (std::size_t j = 0; j < partitions.size(); ++j)
                    {
                        auto i = Last ? partitions.size() - 1 - j : j;
                        if (offsets[i] > size - length)
                            continue;
                        auto found = visit(i);
                        if (found >= 0)
                            return std::next(first, found);
                    }
                    return last;
                }
                else
                {
                    // Each locality independently advances to its next partition,
                    // with one pattern and border buffer in flight per locality.
                    std::map<hpx::id_type, std::vector<std::size_t>> owners;
                    for (std::size_t j = 0; j < partitions.size(); ++j)
                    {
                        auto i = Last ? partitions.size() - 1 - j : j;
                        if (offsets[i] <= size - length)
                            owners[get_partition_locality(
                                       partitions[i].partition_id)]
                                .push_back(i);
                    }
                    pending.reserve(owners.size());
                    // Keep the ranges and visit callable alive until even a
                    // partially launched batch has finished.
                    hpx::detail::try_catch_exception_ptr(
                        [&] {
                            for (auto& group : owners)
                                pending.emplace_back(hpx::async(
                                    [&visit, indices = HPX_MOVE(group.second)]()
                                        -> diff {
                                        for (auto i : indices)
                                        {
                                            auto pos = visit(i);
                                            if (pos >= 0)
                                                return pos;
                                        }
                                        return -1;
                                    }));
                        },
                        [&](std::exception_ptr e) {
                            wait_for_started(pending);
                            std::rethrow_exception(e);
                        });
                    wait_for_started(pending);
                    diff best = -1;
                    for (auto pos :
                        get_capture_results<Policy>(HPX_MOVE(pending)))
                        if (pos >= 0 &&
                            (best < 0 || (Last ? pos > best : pos < best)))
                            best = pos;
                    return best < 0 ? last : std::next(first, best);
                }
            };
            return hpx::detail::try_catch_exception_ptr(
                consume, [](std::exception_ptr e) -> Iter {
                    return handle_exception<std::decay_t<decltype(sync)>,
                        Iter>::call(HPX_MOVE(e));
                });
        };
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            return result::get(hpx::parallel::execution::async_execute(
                policy.executor(), HPX_MOVE(run)));
        else
            return result::get(run());
    }
}    // namespace hpx::parallel::detail
