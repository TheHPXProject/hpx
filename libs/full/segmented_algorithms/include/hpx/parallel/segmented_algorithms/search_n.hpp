//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/segmented_policy.hpp>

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

    struct equal_run_summary
    {
        std::ptrdiff_t length = 0;
        std::ptrdiff_t prefix = 0;
        std::ptrdiff_t suffix = 0;
        std::ptrdiff_t found = -1;
    };

    // Concatenate two consecutive ranges, preserving the earliest match.
    inline equal_run_summary join_equal_runs(equal_run_summary left,
        equal_run_summary const& right, std::ptrdiff_t count)
    {
        if (left.found < 0)
        {
            if (right.prefix >= count - left.suffix)
                left.found = left.length - left.suffix;
            else if (right.found >= 0)
                left.found = left.length + right.found;
        }
        if (left.prefix == left.length)
            left.prefix += right.prefix;
        left.suffix = right.suffix == right.length ?
            left.suffix + right.length :
            right.suffix;
        left.length += right.length;
        return left;
    }

    struct summarize_equal_run
      : algorithm<summarize_equal_run, equal_run_summary>
    {
        constexpr summarize_equal_run() noexcept
          : algorithm<summarize_equal_run, equal_run_summary>(
                "summarize_equal_run")
        {
        }

        template <typename Policy, typename Iter, typename Value, typename Pred,
            typename Proj>
        static equal_run_summary sequential(Policy, Iter first, Iter last,
            std::ptrdiff_t count, Value const& value, Pred pred, Proj proj,
            std::ptrdiff_t)
        {
            equal_run_summary result;
            for (; first != last; ++first)
            {
                if (HPX_INVOKE(pred, HPX_INVOKE(proj, *first), value))
                {
                    if (result.length == result.prefix)
                        ++result.prefix;
                    ++result.suffix;
                    if (result.suffix == count && result.found < 0)
                        result.found = result.length - (count - 1);
                }
                else
                    result.suffix = 0;
                ++result.length;
            }
            return result;
        }

        template <typename Policy, typename Iter, typename Value, typename Pred,
            typename Proj>
        static equal_run_summary parallel(Policy policy, Iter first, Iter last,
            std::ptrdiff_t count, Value const& value, Pred pred, Proj proj,
            std::ptrdiff_t chunk_size)
        {
            auto const length = std::distance(first, last);
            auto const chunks =
                length / chunk_size + (length % chunk_size != 0);
            std::vector<equal_run_summary> summaries(
                static_cast<std::size_t>(chunks));
            auto begin = hpx::util::counting_iterator<std::ptrdiff_t>(0);
#if defined(HPX_HAVE_DATAPAR)
            auto const& scalar_policy =
                hpx::execution::experimental::to_non_simd(policy);
#else
            auto const& scalar_policy = policy;
#endif
            hpx::transform(scalar_policy, begin, begin + chunks,
                summaries.begin(), [=, &value](std::ptrdiff_t index) {
                    auto const offset = index * chunk_size;
                    auto lo = std::next(first, offset);
                    auto hi =
                        std::next(lo, (std::min) (chunk_size, length - offset));
                    return sequential(
                        policy, lo, hi, count, value, pred, proj, chunk_size);
                });
            equal_run_summary result;
            for (auto const& part : summaries)
                result = join_equal_runs(result, part, count);
            return result;
        }
    };

    template <typename Policy, typename Iter, typename Size, typename T,
        typename Pred, typename Proj>
    auto segmented_search_n(Policy policy, Iter first, Iter last, Size count,
        T const& value, Pred pred, Proj proj, std::ptrdiff_t chunk_size = 65536)
    {
        using result = util::detail::algorithm_result<Policy, Iter>;
        if (count <= 0)
            return result::get(HPX_MOVE(first));
        if (std::cmp_greater(+count, std::distance(first, last)))
            return result::get(HPX_MOVE(last));
        auto run = [=, pred = HPX_MOVE(pred), proj = HPX_MOVE(proj)]() mutable {
            auto sync = hpx::execution::experimental::to_non_task(policy);
            auto const needed = static_cast<std::ptrdiff_t>(count);
            equal_run_summary combined;
            std::vector<hpx::future<equal_run_summary>> pending;
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    auto projected = HPX_INVOKE(proj, value);
                    auto ranges = make_partition_ranges(first, last);
                    using is_seq = hpx::is_sequenced_execution_policy<Policy>;
                    if constexpr (!is_seq::value)
                        pending.reserve(ranges.size());
                    for (auto const& range : ranges)
                    {
                        auto operation = dispatch_async(range.partition_id,
                            summarize_equal_run{}, sync, is_seq{}, range.first,
                            range.last, needed, projected, pred, proj,
                            chunk_size);
                        if constexpr (is_seq::value)
                        {
                            combined = join_equal_runs(combined,
                                get_capture_result<Policy>(HPX_MOVE(operation)),
                                needed);
                            if (combined.found >= 0)
                                break;
                        }
                        else
                            pending.emplace_back(HPX_MOVE(operation));
                    }
                    if constexpr (!is_seq::value)
                    {
                        wait_for_started(pending);
                        for (auto const& part :
                            get_capture_results<Policy>(HPX_MOVE(pending)))
                            combined = join_equal_runs(combined, part, needed);
                    }
                },
                [&](std::exception_ptr e) {
                    wait_for_started(pending);
                    handle_exception<std::decay_t<decltype(sync)>>::call(
                        HPX_MOVE(e));
                });
            return combined.found < 0 ? last : std::next(first, combined.found);
        };
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            return result::get(hpx::parallel::execution::async_execute(
                policy.executor(), HPX_MOVE(run)));
        else
            return result::get(run());
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {
    HPX_CXX_EXPORT template <
        hpx::parallel::detail::segmented_execution_policy Policy,
        hpx::segmented_iterator Iter, typename Size, typename T,
        typename Pred = hpx::parallel::detail::equal_to,
        typename Proj = hpx::identity>
        requires std::is_integral_v<Size>
    auto hpx_invoke(hpx::search_n_t, Policy policy, Iter first, Iter last,
        Size count, T const& value, Pred pred = {}, Proj proj = {})
    {
        return parallel::detail::segmented_search_n(
            parallel::detail::normalize_segmented_policy(HPX_MOVE(policy)),
            first, last, count, value, HPX_MOVE(pred), HPX_MOVE(proj));
    }
    HPX_CXX_EXPORT template <hpx::segmented_iterator Iter, typename Size,
        typename T, typename Pred = hpx::parallel::detail::equal_to,
        typename Proj = hpx::identity>
        requires std::is_integral_v<Size>
    Iter hpx_invoke(hpx::search_n_t tag, Iter first, Iter last, Size count,
        T const& value, Pred pred = {}, Proj proj = {})
    {
        return hpx_invoke(tag, hpx::execution::seq, first, last, count, value,
            HPX_MOVE(pred), HPX_MOVE(proj));
    }
}    // namespace hpx::segmented
