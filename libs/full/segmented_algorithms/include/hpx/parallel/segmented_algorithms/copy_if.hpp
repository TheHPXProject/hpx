//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/segmented_algorithms/detail/selection.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <vector>
#endif

namespace hpx::parallel::detail {

    template <typename T, bool Invert>
    struct collect_copy_if
      : algorithm<collect_copy_if<T, Invert>, std::vector<T>>
    {
        constexpr collect_copy_if() noexcept
          : algorithm<collect_copy_if, std::vector<T>>("collect_copy_if")
        {
        }

        template <typename ExPolicy, typename I, typename Pred>
        static std::vector<T> sequential(ExPolicy&&, I first, I last, Pred pred)
        {
            std::vector<T> selected;
            std::copy_if(first, last, std::back_inserter(selected),
                [&pred](auto&& value) {
                    bool const matched = static_cast<bool>(
                        HPX_INVOKE(pred, HPX_FORWARD(decltype(value), value)));
                    if constexpr (Invert)
                        return !matched;
                    else
                        return matched;
                });
            return selected;
        }
    };

    template <bool Invert = false, typename ExPolicy, typename I, typename O,
        typename Pred>
    auto run_copy_if(ExPolicy&& policy, I first, I last, O dest, Pred pred)
    {
        using input_local =
            typename hpx::traits::segmented_iterator_traits<I>::local_iterator;
        using value_type = typename std::iterator_traits<I>::value_type;
        return with_selection_policy(HPX_FORWARD(ExPolicy, policy),
            [=, pred = HPX_MOVE(pred)](auto const& sync) mutable {
                for_each_selection_batch(sync, first, last,
                    collect_copy_if<value_type, Invert>{}, pred,
                    [&](auto& selected) {
                        write_selected_batch<input_local>(sync, dest, selected);
                    });
                return dest;
            });
    }
}    // namespace hpx::parallel::detail
namespace hpx::segmented {

    /// Copy matching elements in input order to a segmented destination.
    /// The input and output partitions may have different sizes and owners.
    /// \returns The position just past the last value written.
    HPX_CXX_EXPORT template <hpx::segmented_iterator I,
        hpx::segmented_iterator O, typename Pred>
    O hpx_invoke(hpx::copy_if_t, I first, I last, O dest, Pred pred)
    {
        return parallel::detail::run_copy_if(
            execution::seq, first, last, dest, HPX_MOVE(pred));
    }

    /// Evaluate a serializable predicate on the owners of the input segments.
    /// Task policies return a future for the final output position.
    HPX_CXX_EXPORT template <hpx::execution_policy ExPolicy,
        hpx::segmented_iterator I, hpx::segmented_iterator O, typename Pred>
        requires(!hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
    auto hpx_invoke(
        hpx::copy_if_t, ExPolicy&& policy, I first, I last, O dest, Pred pred)
    {
        return parallel::detail::run_copy_if(
            HPX_FORWARD(ExPolicy, policy), first, last, dest, HPX_MOVE(pred));
    }
}    // namespace hpx::segmented
