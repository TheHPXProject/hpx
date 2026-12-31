//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/parallel/segmented_algorithms/copy_if.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <vector>
#endif

namespace hpx::parallel::detail {
    // The colocated continuation must be default constructible on receipt.
    // Vector serialization uses the element's construction hooks.
    template <typename Pred>
    struct transported_remove_predicate
    {
        std::vector<Pred> predicate;

        template <typename T>
        decltype(auto) operator()(T&& value)
        {
            return HPX_INVOKE(predicate.front(), HPX_FORWARD(T, value));
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & predicate;
        }
    };

    template <typename Policy, typename I, typename O, typename Pred>
    auto run_remove_copy_if(Policy&& policy, I first, I last, O dest, Pred pred)
    {
        if constexpr (std::is_default_constructible_v<Pred>)
        {
            return run_copy_if<true>(
                HPX_FORWARD(Policy, policy), first, last, dest, HPX_MOVE(pred));
        }
        else
        {
            transported_remove_predicate<Pred> transported;
            transported.predicate.emplace_back(HPX_MOVE(pred));
            return run_copy_if<true>(HPX_FORWARD(Policy, policy), first, last,
                dest, HPX_MOVE(transported));
        }
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {
    /// Copy elements for which the predicate is false.
    /// \returns The end of the selected output.
    HPX_CXX_EXPORT template <hpx::segmented_iterator I,
        hpx::segmented_iterator O, typename Pred>
    auto hpx_invoke(hpx::remove_copy_if_t, I first, I last, O dest, Pred pred)
    {
        return parallel::detail::run_remove_copy_if(
            execution::seq, first, last, dest, HPX_MOVE(pred));
    }

    /// Copy elements for which the predicate is false.
    /// \returns The end of the selected output.
    HPX_CXX_EXPORT template <hpx::execution_policy ExPolicy,
        hpx::segmented_iterator I, hpx::segmented_iterator O, typename Pred>
        requires(!hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
    auto hpx_invoke(hpx::remove_copy_if_t, ExPolicy&& policy, I first, I last,
        O dest, Pred pred)
    {
        return parallel::detail::run_remove_copy_if(
            HPX_FORWARD(ExPolicy, policy), first, last, dest, HPX_MOVE(pred));
    }
}    // namespace hpx::segmented
