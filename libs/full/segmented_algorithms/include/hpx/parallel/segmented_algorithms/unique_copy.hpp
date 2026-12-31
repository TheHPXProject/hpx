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
#include <optional>
#include <vector>
#endif

namespace hpx::parallel::detail {
    template <typename T>
    struct collect_unique : algorithm<collect_unique<T>, std::vector<T>>
    {
        collect_unique()
          : algorithm<collect_unique, std::vector<T>>("collect_unique")
        {
        }
        template <typename Policy, typename I, typename Pred>
        static std::vector<T> sequential(Policy&&, I first, I last, Pred pred)
        {
            std::vector<T> selected;
            std::unique_copy(first, last, std::back_inserter(selected),
                [&](auto&& lhs, auto&& rhs) {
                    return HPX_INVOKE(pred, HPX_FORWARD(decltype(lhs), lhs),
                        HPX_FORWARD(decltype(rhs), rhs));
                });
            return selected;
        }
    };
    template <typename Policy, typename I, typename O, typename Pred>
    auto run_unique_copy(Policy&& policy, I first, I last, O dest, Pred pred)
    {
        using local =
            typename hpx::traits::segmented_iterator_traits<I>::local_iterator;
        using value = typename std::iterator_traits<I>::value_type;
        return with_selection_policy(HPX_FORWARD(Policy, policy),
            [=, pred = HPX_MOVE(pred)](auto const& sync) mutable {
                std::optional<value> previous;
                for_each_selection_batch(sync, first, last,
                    collect_unique<value>{}, pred, [&](auto& batch) {
                        // Each dispatched input is nonempty. Suppress its
                        // first run if it continues the previous batch.
                        bool const skip = previous &&
                            HPX_INVOKE(pred, *previous, batch.front());
                        if (skip && batch.size() == 1)
                            return;
                        previous.emplace(batch.back());
                        write_selected_batch<local>(sync, dest, batch, skip);
                    });
                return dest;
            });
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {
    /// Copy the first element of each adjacent equivalence class.
    /// \returns The end of the selected output.
    HPX_CXX_EXPORT template <hpx::segmented_iterator I,
        hpx::segmented_iterator O,
        typename Pred = hpx::parallel::detail::equal_to>
    auto hpx_invoke(
        hpx::unique_copy_t, I first, I last, O dest, Pred pred = Pred{})
    {
        return parallel::detail::run_unique_copy(
            execution::seq, first, last, dest, HPX_MOVE(pred));
    }

    /// Copy the first element of each adjacent equivalence class.
    /// \returns The end of the selected output.
    HPX_CXX_EXPORT template <hpx::execution_policy ExPolicy,
        hpx::segmented_iterator I, hpx::segmented_iterator O,
        typename Pred = hpx::parallel::detail::equal_to>
        requires(!hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
    auto hpx_invoke(hpx::unique_copy_t, ExPolicy&& policy, I first, I last,
        O dest, Pred pred = Pred{})
    {
        return parallel::detail::run_unique_copy(
            HPX_FORWARD(ExPolicy, policy), first, last, dest, HPX_MOVE(pred));
    }
}    // namespace hpx::segmented
