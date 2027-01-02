//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/distribution_policies.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/runtime_distributed.hpp>

#include <hpx/parallel/segmented_algorithms/copy.hpp>
#include <hpx/parallel/segmented_algorithms/detail/capture_dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/dispatch.hpp>
#include <hpx/parallel/segmented_algorithms/detail/segmented_policy.hpp>
#include <hpx/parallel/segmented_algorithms/merge.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {

    template <typename Policy, typename Iter, typename Comp>
    void segmented_inplace_merge(
        Policy policy, Iter first, Iter middle, Iter last, Comp comp)
    {
        using traits = hpx::traits::segmented_iterator_traits<Iter>;
        using is_seq = hpx::is_sequenced_execution_policy<Policy>;
        using local_iterator = typename traits::local_iterator;

        auto ranges = make_partition_ranges(first, last);
        if (ranges.size() == 1)
        {
            auto const& range = ranges.front();
            dispatch(range.partition_id, inplace_merge<local_iterator>{},
                policy, is_seq{}, range.first, traits::local(middle),
                range.last, HPX_MOVE(comp), hpx::identity{});
            return;
        }

        // Match even the partial first and last output partitions. Segmented
        // merge uses merge-path cuts to fetch just the input slices for each
        // destination, and the final moves stay on their respective owners.
        std::vector<std::size_t> sizes;
        std::vector<hpx::id_type> owners;
        sizes.reserve(ranges.size());
        owners.reserve(ranges.size());
        for (auto const& range : ranges)
        {
            sizes.push_back(static_cast<std::size_t>(range.last - range.first));
            owners.push_back(get_partition_locality(range.partition_id));
        }

        auto scratch = traits::make_temporary(first,
            static_cast<std::size_t>(last - first),
            hpx::explicit_container_layout(HPX_MOVE(sizes), HPX_MOVE(owners)));
        hpx::merge(policy, first, middle, middle, last, scratch.begin(),
            HPX_MOVE(comp));

        // Overlapping sources are safe to overwrite only after every merge
        // has finished reading. Both phases here use the non-task policy.
        segmented_copy(move<Iter, Iter>{}, policy, scratch.begin(),
            scratch.end(), first, is_seq{});
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Stably merge two adjacent sorted ranges of segmented iterators.
    /// Each owner buffers its output until all source reads have completed.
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

        if constexpr (!hpx::parallel::detail::segmented_execution_policy<
                          Policy>)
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
