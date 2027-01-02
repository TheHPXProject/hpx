//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/parallel/segmented_algorithms/is_heap_until.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::segmented {

    /// Return whether a distributed range satisfies the heap property.
    HPX_CXX_EXPORT template <typename SegIter,
        typename Comp = hpx::parallel::detail::less>
        requires(hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    bool hpx_invoke(
        hpx::is_heap_t, SegIter first, SegIter last, Comp comp = Comp())
    {
        return hpx::is_heap_until(first, last, HPX_MOVE(comp)) == last;
    }

    /// Return whether a distributed range is a heap under an execution policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter,
        typename Comp = hpx::parallel::detail::less>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, bool> hpx_invoke(
        hpx::is_heap_t, ExPolicy&& policy, SegIter first, SegIter last,
        Comp comp = Comp())
    {
        auto until = hpx::is_heap_until(
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(comp));
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            return HPX_MOVE(until).then([last](hpx::future<SegIter> ready) {
                return ready.get() == last;
            });
        }
        else
        {
            return until == last;
        }
    }

    /// Return whether projected distributed elements satisfy the heap property.
    HPX_CXX_EXPORT template <typename SegIter,
        typename Comp = hpx::parallel::detail::less,
        typename Proj = hpx::identity>
        requires(hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    bool hpx_invoke(hpx::ranges::is_heap_t, SegIter first, SegIter last,
        Comp comp = Comp(), Proj proj = Proj())
    {
        return hpx::ranges::is_heap_until(
                   first, last, HPX_MOVE(comp), HPX_MOVE(proj)) == last;
    }

    /// Return whether projected distributed elements satisfy a policy heap.
    HPX_CXX_EXPORT template <typename ExPolicy, typename SegIter,
        typename Comp = hpx::parallel::detail::less,
        typename Proj = hpx::identity>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            hpx::segmented_iterator<SegIter> &&
            std::random_access_iterator<SegIter>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, bool> hpx_invoke(
        hpx::ranges::is_heap_t, ExPolicy&& policy, SegIter first, SegIter last,
        Comp comp = Comp(), Proj proj = Proj())
    {
        auto until = hpx::ranges::is_heap_until(HPX_FORWARD(ExPolicy, policy),
            first, last, HPX_MOVE(comp), HPX_MOVE(proj));
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            return HPX_MOVE(until).then([last](hpx::future<SegIter> ready) {
                return ready.get() == last;
            });
        }
        else
        {
            return until == last;
        }
    }
}    // namespace hpx::segmented
