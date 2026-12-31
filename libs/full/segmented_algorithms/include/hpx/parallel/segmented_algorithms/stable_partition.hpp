//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/parallel/segmented_algorithms/partition_copy.hpp>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <vector>
#endif

namespace hpx::parallel::detail {
    template <typename Policy, typename I, typename Pred>
    auto run_stable_partition(Policy&& policy, I first, I last, Pred pred)
    {
        using local =
            typename hpx::traits::segmented_iterator_traits<I>::local_iterator;
        using value = typename std::iterator_traits<I>::value_type;
        return with_selection_policy(HPX_FORWARD(Policy, policy),
            [=, pred = HPX_MOVE(pred)](auto const& sync) mutable {
                I dest = first;
                // True values fit in the input prefix already read. Retain
                // false values in encounter order until their output is safe.
                std::vector<std::vector<value>> rejected;
                for_each_selection_batch(sync, first, last,
                    collect_partition<value>{}, pred, [&](auto& batch) {
                        write_selected_batch<local>(sync, dest, batch.first);
                        if (!batch.second.empty())
                            rejected.push_back(HPX_MOVE(batch.second));
                    });
                I const boundary = dest;
                for (auto& batch : rejected)
                    write_selected_batch<local>(sync, dest, batch);
                return boundary;
            });
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {
    /// Partition a segmented range while preserving order in both groups.
    /// \returns The first element of the false group.
    HPX_CXX_EXPORT template <hpx::segmented_iterator I, typename Pred>
    auto hpx_invoke(hpx::stable_partition_t, I first, I last, Pred pred)
    {
        return parallel::detail::run_stable_partition(
            execution::seq, first, last, HPX_MOVE(pred));
    }

    /// Partition a segmented range while preserving order in both groups.
    /// \returns The first element of the false group.
    HPX_CXX_EXPORT template <hpx::execution_policy ExPolicy,
        hpx::segmented_iterator I, typename Pred>
        requires(!hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
    auto hpx_invoke(
        hpx::stable_partition_t, ExPolicy&& policy, I first, I last, Pred pred)
    {
        return parallel::detail::run_stable_partition(
            HPX_FORWARD(ExPolicy, policy), first, last, HPX_MOVE(pred));
    }
}    // namespace hpx::segmented
