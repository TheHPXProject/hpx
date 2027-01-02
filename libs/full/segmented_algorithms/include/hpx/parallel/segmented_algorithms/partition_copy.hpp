//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/parallel/segmented_algorithms/detail/selection.hpp>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::detail {
    template <typename T>
    struct collect_partition
      : algorithm<collect_partition<T>,
            std::pair<std::vector<T>, std::vector<T>>>
    {
        using batch = std::pair<std::vector<T>, std::vector<T>>;
        collect_partition()
          : algorithm<collect_partition, batch>("collect_partition")
        {
        }
        template <typename Policy, typename I, typename Pred>
        static batch sequential(Policy&&, I first, I last, Pred pred)
        {
            batch result;
            std::partition_copy(first, last, std::back_inserter(result.first),
                std::back_inserter(result.second), [&](auto&& value) {
                    return HPX_INVOKE(
                        pred, HPX_FORWARD(decltype(value), value));
                });
            return result;
        }
    };
    template <typename Policy, typename I, typename O1, typename O2,
        typename Pred>
    auto run_partition_copy(
        Policy&& policy, I first, I last, O1 yes, O2 no, Pred pred)
    {
        using local =
            typename hpx::traits::segmented_iterator_traits<I>::local_iterator;
        using value = typename std::iterator_traits<I>::value_type;
        return with_selection_policy(HPX_FORWARD(Policy, policy),
            [=, pred = HPX_MOVE(pred)](auto const& sync) mutable {
                for_each_selection_batch(sync, first, last,
                    collect_partition<value>{}, pred, [&](auto& batch) {
                        write_selected_batch<local>(sync, yes, batch.first);
                        write_selected_batch<local>(sync, no, batch.second);
                    });
                return std::pair{yes, no};
            });
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {
    /// Split a segmented input into two stable output ranges.
    /// \returns The end positions of the true and false outputs.
    HPX_CXX_EXPORT template <hpx::segmented_iterator I,
        hpx::segmented_iterator O1, hpx::segmented_iterator O2, typename Pred>
    auto hpx_invoke(
        hpx::partition_copy_t, I first, I last, O1 yes, O2 no, Pred pred)
    {
        return parallel::detail::run_partition_copy(
            execution::seq, first, last, yes, no, HPX_MOVE(pred));
    }

    /// Split a segmented input into two stable output ranges.
    /// \returns The end positions of the true and false outputs.
    HPX_CXX_EXPORT template <hpx::execution_policy ExPolicy,
        hpx::segmented_iterator I, hpx::segmented_iterator O1,
        hpx::segmented_iterator O2, typename Pred>
        requires(!hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
    auto hpx_invoke(hpx::partition_copy_t, ExPolicy&& policy, I first, I last,
        O1 yes, O2 no, Pred pred)
    {
        return parallel::detail::run_partition_copy(
            HPX_FORWARD(ExPolicy, policy), first, last, yes, no,
            HPX_MOVE(pred));
    }
}    // namespace hpx::segmented
