//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    // Fetch one bounded contiguous global range, including ranges that cross
    // partition boundaries. Each partition is read with one remote action.
    template <typename ExPolicy, typename SegIter>
    auto segmented_heap_values(ExPolicy const&, SegIter first, SegIter last)
    {
        using traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using local_iterator = typename traits::local_iterator;
        using value_type = typename std::iterator_traits<SegIter>::value_type;

        std::vector<value_type> values;
        values.reserve(static_cast<std::size_t>(last - first));

        while (first != last)
        {
            auto segment = traits::segment(first);
            auto const last_segment = traits::segment(last);
            auto local_first = traits::local(first);
            auto local_last = segment == last_segment ? traits::local(last) :
                                                        traits::end(segment);

            while (local_first == local_last && segment != last_segment)
            {
                ++segment;
                local_first = traits::begin(segment);
                local_last = segment == last_segment ? traits::local(last) :
                                                       traits::end(segment);
            }

            auto const count = std::distance(local_first, local_last);
            if (count == 0)
            {
                throw std::logic_error("invalid segmented heap range");
            }
            std::vector<indexed_partition_range<local_iterator>> ranges{
                {0, {traits::get_id(segment), local_first, local_last}}};
            auto captured = get_capture_result<ExPolicy>(
                capture_async<value_type, local_iterator>(
                    traits::get_id(segment), HPX_MOVE(ranges)));
            values.insert(values.end(),
                std::make_move_iterator(captured.values.begin()),
                std::make_move_iterator(captured.values.end()));
            first += count;
        }
        return values;
    }

    template <typename ExPolicy, typename SegIter, typename Comp, typename Proj>
    std::size_t segmented_heap_check_block(ExPolicy const& policy,
        SegIter first, std::size_t child_first, std::size_t child_last,
        std::size_t length, Comp& comp, Proj& proj)
    {
        auto const parent_first = (child_first - 1) / 2;
        auto const parent_last = (child_last - 2) / 2 + 1;
        auto parents = segmented_heap_values(policy,
            first + static_cast<std::ptrdiff_t>(parent_first),
            first + static_cast<std::ptrdiff_t>(parent_last));
        auto children = segmented_heap_values(policy,
            first + static_cast<std::ptrdiff_t>(child_first),
            first + static_cast<std::ptrdiff_t>(child_last));

        for (std::size_t index = child_first; index != child_last; ++index)
        {
            auto const parent = (index - 1) / 2 - parent_first;
            if (HPX_INVOKE(comp, HPX_INVOKE(proj, parents[parent]),
                    HPX_INVOKE(proj, children[index - child_first])))
            {
                return index;
            }
        }
        return length;
    }

    template <typename ExPolicy, typename SegIter, typename Comp, typename Proj>
    SegIter segmented_heap_until(ExPolicy const& policy, SegIter first,
        SegIter last, Comp& comp, Proj& proj)
    {
        using value_type = typename std::iterator_traits<SegIter>::value_type;
        constexpr std::size_t block_size = (std::min) (std::size_t{16384},
            max_capture_batch_elements<value_type, value_type>());
        constexpr std::size_t max_pending = 4;

        try
        {
            auto const length = static_cast<std::size_t>(last - first);
            if (length < 2)
                return last;

            if constexpr (hpx::is_sequenced_execution_policy_v<ExPolicy>)
            {
                for (std::size_t begin = 1; begin != length;)
                {
                    auto const end = (std::min) (length, begin + block_size);
                    auto const failed = segmented_heap_check_block(
                        policy, first, begin, end, length, comp, proj);
                    if (failed != length)
                        return first + static_cast<std::ptrdiff_t>(failed);
                    begin = end;
                }
            }
            else
            {
                for (std::size_t begin = 1; begin != length;)
                {
                    std::vector<hpx::future<std::size_t>> pending;
                    pending.reserve(max_pending);
                    hpx::detail::try_catch_exception_ptr(
                        [&] {
                            for (std::size_t i = 0;
                                i != max_pending && begin != length; ++i)
                            {
                                auto const end =
                                    (std::min) (length, begin + block_size);
                                pending.push_back(hpx::async(policy.executor(),
                                    [policy, first, begin, end, length, comp,
                                        proj]() mutable {
                                        return segmented_heap_check_block(
                                            policy, first, begin, end, length,
                                            comp, proj);
                                    }));
                                begin = end;
                            }
                        },
                        [&](std::exception_ptr ep) {
                            wait_for_started(pending);
                            std::rethrow_exception(HPX_MOVE(ep));
                        });

                    // Drain before collecting results: the collector may
                    // allocate, but started workers must finish even if it
                    // fails.
                    wait_for_started(pending);
                    auto completed =
                        get_capture_results<ExPolicy>(HPX_MOVE(pending));
                    std::size_t failed = length;
                    for (auto const index : completed)
                        failed = (std::min) (failed, index);
                    if (failed != length)
                        return first + static_cast<std::ptrdiff_t>(failed);
                }
            }
            return last;
        }
        catch (...)
        {
            return hpx::parallel::detail::handle_exception<ExPolicy,
                SegIter>::call();
        }
    }

    template <typename ExPolicy, typename SegIter, typename Comp, typename Proj>
    auto segmented_heap_until_result(
        ExPolicy&& policy, SegIter first, SegIter last, Comp comp, Proj proj)
    {
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            try
            {
                auto executor = policy.executor();
                return hpx::async(executor,
                    [policy = HPX_FORWARD(ExPolicy, policy), first, last,
                        comp = HPX_MOVE(comp),
                        proj = HPX_MOVE(proj)]() mutable {
                        return segmented_heap_until(
                            policy(hpx::execution::non_task), first, last, comp,
                            proj);
                    });
            }
            catch (...)
            {
                return hpx::parallel::detail::handle_exception<ExPolicy,
                    SegIter>::call();
            }
        }
        else
        {
            return segmented_heap_until(policy, first, last, comp, proj);
        }
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Return the first element that violates the heap property across
    /// partitions. Input blocks are fetched in bounded batches.
    HPX_CXX_EXPORT template <typename SegIter,
        typename Comp = hpx::parallel::detail::less>
        requires(hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::is_heap_until_t, SegIter first, SegIter last, Comp comp = Comp())
    {
        return hpx::parallel::detail::segmented_heap_until_result(
            hpx::execution::seq, first, last, HPX_MOVE(comp), hpx::identity_v);
    }

    /// Return the first heap violation using the given execution policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter,
        typename Comp = hpx::parallel::detail::less>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, SegIter>
    hpx_invoke(hpx::is_heap_until_t, ExPolicy&& policy, SegIter first,
        SegIter last, Comp comp = Comp())
    {
        return hpx::parallel::detail::segmented_heap_until_result(
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(comp),
            hpx::identity_v);
    }

    /// Return the first heap violation using a projection.
    HPX_CXX_EXPORT template <typename SegIter,
        typename Comp = hpx::parallel::detail::less,
        typename Proj = hpx::identity>
        requires(hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    SegIter hpx_invoke(hpx::ranges::is_heap_until_t, SegIter first,
        SegIter last, Comp comp = Comp(), Proj proj = Proj())
    {
        return hpx::parallel::detail::segmented_heap_until_result(
            hpx::execution::seq, first, last, HPX_MOVE(comp), HPX_MOVE(proj));
    }

    /// Return the first projected heap violation using an execution policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter,
        typename Comp = hpx::parallel::detail::less,
        typename Proj = hpx::identity>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, SegIter>
    hpx_invoke(hpx::ranges::is_heap_until_t, ExPolicy&& policy, SegIter first,
        SegIter last, Comp comp = Comp(), Proj proj = Proj())
    {
        return hpx::parallel::detail::segmented_heap_until_result(
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(comp),
            HPX_MOVE(proj));
    }
}    // namespace hpx::segmented
