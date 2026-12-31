//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/parallel/segmented_algorithms/copy_if.hpp>

namespace hpx::parallel::detail {
    template <typename T>
    struct keep_unless_equal
    {
        T value;
        template <typename U>
        bool operator()(U&& element)
        {
            return !(element == value);
        }
        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & value;
        }
    };
    template <typename Policy, typename I, typename O, typename T>
    auto run_remove_copy(
        Policy&& policy, I first, I last, O dest, T const& value)
    {
        return run_copy_if(HPX_FORWARD(Policy, policy), first, last, dest,
            keep_unless_equal<T>{value});
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {
    /// Copy elements unequal to the given value.
    /// \returns The end of the selected output.
    HPX_CXX_EXPORT template <hpx::segmented_iterator I,
        hpx::segmented_iterator O, typename T>
    auto hpx_invoke(hpx::remove_copy_t, I first, I last, O dest, T const& value)
    {
        return parallel::detail::run_remove_copy(
            execution::seq, first, last, dest, value);
    }

    /// Copy elements unequal to the given value.
    /// \returns The end of the selected output.
    HPX_CXX_EXPORT template <hpx::execution_policy ExPolicy,
        hpx::segmented_iterator I, hpx::segmented_iterator O, typename T>
        requires(!hpx::execution_policy_has_scheduler_executor_v<ExPolicy>)
    auto hpx_invoke(hpx::remove_copy_t, ExPolicy&& policy, I first, I last,
        O dest, T const& value)
    {
        return parallel::detail::run_remove_copy(
            HPX_FORWARD(ExPolicy, policy), first, last, dest, value);
    }
}    // namespace hpx::segmented
