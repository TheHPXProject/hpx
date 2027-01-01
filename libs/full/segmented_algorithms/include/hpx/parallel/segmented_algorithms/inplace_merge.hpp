//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/runtime_distributed.hpp>

#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/segmented_policy.hpp>
#include <hpx/parallel/segmented_algorithms/sort.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <utility>
#endif

namespace hpx::parallel::detail {

    template <typename LocalIter>
    struct inplace_merge_on_owner
      : algorithm<inplace_merge_on_owner<LocalIter>, bool>
    {
        constexpr inplace_merge_on_owner() noexcept
          : algorithm<inplace_merge_on_owner, bool>("inplace_merge_on_owner")
        {
        }

        template <typename Policy, typename Comp>
        static bool sequential(Policy const& policy,
            segmented_sort_block<LocalIter> const& runs, std::ptrdiff_t split,
            Comp comp)
        {
            if (runs.size() == 1)
            {
                using traits =
                    hpx::traits::segmented_local_iterator_traits<LocalIter>;
                auto first = traits::local(runs.front().first);
                hpx::inplace_merge(policy, first, first + split,
                    traits::local(runs.front().last), HPX_MOVE(comp));
            }
            else
            {
                // Input and output overlap. Finish collecting both sorted runs
                // before overwriting any of their elements.
                auto values = segmented_sort_fetch_block(policy, runs);
                hpx::inplace_merge(policy, values.begin(),
                    values.begin() + split, values.end(), HPX_MOVE(comp));
                segmented_sort_store_block(policy, runs, values.begin());
            }
            return true;
        }

        template <typename Policy, typename Comp>
        static bool parallel(Policy const& policy,
            segmented_sort_block<LocalIter> const& runs, std::ptrdiff_t split,
            Comp comp)
        {
            return sequential(policy, runs, split, HPX_MOVE(comp));
        }
    };

    template <typename Policy, typename Iter, typename Comp>
    void segmented_inplace_merge(
        Policy policy, Iter first, Iter middle, Iter last, Comp comp)
    {
        using traits = hpx::traits::segmented_iterator_traits<Iter>;
        using operation =
            inplace_merge_on_owner<typename traits::local_iterator>;
        using is_seq = hpx::is_sequenced_execution_policy<Policy>;

        auto runs = segmented_sort_runs(first, last);
        auto host = segmented_sort_host(runs, {});
        auto split = std::distance(first, middle);
        if (host == hpx::find_here())
        {
            operation{}.call2(policy, is_seq{}, runs, split, HPX_MOVE(comp));
        }
        else
        {
            dispatch(host, operation{}, policy, is_seq{}, HPX_MOVE(runs), split,
                HPX_MOVE(comp));
        }
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Stably merge two adjacent sorted ranges of segmented iterators.
    /// A single partition is merged directly. Across partitions, the locality
    /// holding the most participating elements buffers the subrange before
    /// writing it back. Its temporary storage is linear in the subrange size.
    HPX_CXX_EXPORT template <hpx::execution_policy Policy,
        hpx::segmented_iterator Iter,
        typename Comp = hpx::parallel::detail::less>
        requires std::random_access_iterator<Iter>
    auto hpx_invoke(hpx::inplace_merge_t, Policy policy, Iter first,
        Iter middle, Iter last, Comp comp = {})
    {
        using result = hpx::parallel::util::detail::algorithm_result<Policy>;
        auto work = [first, middle, last, comp = HPX_MOVE(comp)](
                        auto owner_policy) mutable {
            if (first != middle && middle != last)
            {
                hpx::parallel::detail::segmented_inplace_merge(
                    hpx::execution::experimental::to_non_task(owner_policy),
                    first, middle, last, HPX_MOVE(comp));
            }
        };

        if constexpr (hpx::execution_policy_has_scheduler_executor_v<Policy>)
        {
            // Start the coordinator on the caller's scheduler. Remote owners
            // need a locality-independent executor for the same policy kind.
            auto owner_policy = [&]() {
                if constexpr (hpx::is_sequenced_execution_policy_v<Policy>)
                    return policy.on(hpx::execution::seq.executor());
                else
                    return policy.on(hpx::execution::par.executor());
            }();
            return result::get(hpx::parallel::execution::async_execute(
                policy.executor(), HPX_MOVE(work), HPX_MOVE(owner_policy)));
        }
        else
        {
            if (first == middle || middle == last)
                return result::get();
            auto owner_policy =
                hpx::parallel::detail::normalize_segmented_policy(
                    HPX_MOVE(policy));
            if constexpr (hpx::is_async_execution_policy_v<Policy>)
                return hpx::parallel::execution::async_execute(
                    owner_policy.executor(), HPX_MOVE(work), owner_policy);
            else
                work(HPX_MOVE(owner_policy));
        }
    }

    /// Stably merge two adjacent sorted segmented ranges in sequence.
    HPX_CXX_EXPORT template <hpx::segmented_iterator Iter,
        typename Comp = hpx::parallel::detail::less>
        requires std::random_access_iterator<Iter>
    void hpx_invoke(hpx::inplace_merge_t tag, Iter first, Iter middle,
        Iter last, Comp comp = {})
    {
        hpx_invoke(
            tag, hpx::execution::seq, first, middle, last, HPX_MOVE(comp));
    }
}    // namespace hpx::segmented
