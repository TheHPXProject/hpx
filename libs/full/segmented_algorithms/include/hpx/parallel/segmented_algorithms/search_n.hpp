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
            std::ptrdiff_t count, Value const& value, Pred pred, Proj proj)
        {
            equal_run_summary result;
            for (; first != last; ++first)
            {
                auto const match =
                    HPX_INVOKE(pred, HPX_INVOKE(proj, *first), value);
                if (match)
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
    };

    template <typename Policy, typename Iter, typename Size, typename T,
        typename Pred, typename Proj>
    auto segmented_search_n(Policy policy, Iter first, Iter last, Size count,
        T const& value, Pred pred, Proj proj)
    {
        using result = util::detail::algorithm_result<Policy, Iter>;
        if (count <= 0)
            return result::get(HPX_MOVE(first));
        if (std::cmp_greater(+count, std::distance(first, last)))
            return result::get(HPX_MOVE(last));
        auto run = [=, pred = HPX_MOVE(pred), proj = HPX_MOVE(proj)]() mutable {
            auto sync = hpx::execution::experimental::to_non_task(policy);
            auto const needed = static_cast<std::ptrdiff_t>(count);
            constexpr std::size_t window =
                hpx::is_sequenced_execution_policy_v<Policy> ? 1 : 8;
            std::vector<hpx::future<equal_run_summary>> pending;
            pending.reserve(window);
            auto position = first;
            std::ptrdiff_t preceding = 0;
            Iter found = last;
            auto join = [&] {
                wait_for_started(pending);
                auto summaries =
                    get_capture_results<Policy>(std::exchange(pending, {}));
                for (auto const& summary : summaries)
                {
                    if (summary.prefix >= needed - preceding)
                    {
                        found = std::prev(position, preceding);
                        break;
                    }
                    if (summary.found >= 0)
                    {
                        found = std::next(position, summary.found);
                        break;
                    }
                    preceding = summary.suffix == summary.length ?
                        preceding + summary.length :
                        summary.suffix;
                    std::advance(position, summary.length);
                }
                pending.reserve(window);
            };

            // Work is linear in the input length. Only prefix/suffix lengths
            // and the first complete run travel back from the owners.
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    auto projected = HPX_INVOKE(proj, value);
                    for (auto const& range : make_partition_ranges(first, last))
                    {
                        for (auto begin = range.first; begin != range.last;)
                        {
                            constexpr std::ptrdiff_t limit = 65536;
                            auto end = std::next(begin,
                                (std::min) (limit,
                                    std::distance(begin, range.last)));
                            pending.emplace_back(dispatch_async(
                                range.partition_id, summarize_equal_run{}, sync,
                                std::true_type{}, begin, end, needed, projected,
                                pred, proj));
                            begin = end;
                            if (pending.size() == window)
                                join();
                            if (found != last)
                                return;
                        }
                    }
                    if (!pending.empty())
                        join();
                },
                [&](std::exception_ptr e) {
                    wait_for_started(pending);
                    handle_exception<std::decay_t<decltype(sync)>>::call(
                        HPX_MOVE(e));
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
