//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/parallel/segmented_algorithms/detail/segmented_policy.hpp>
#include <hpx/parallel/segmented_algorithms/detail/subsequence.hpp>

namespace hpx::segmented {
    HPX_CXX_EXPORT template <
        hpx::parallel::detail::segmented_execution_policy Policy,
        hpx::segmented_iterator Iter, hpx::segmented_iterator Needle,
        typename Pred = hpx::parallel::detail::equal_to>
    auto hpx_invoke(hpx::find_end_t, Policy policy, Iter first, Iter last,
        Needle s_first, Needle s_last, Pred pred = {})
    {
        return hpx::parallel::detail::segmented_subsequence<true>(
            parallel::detail::normalize_segmented_policy(HPX_MOVE(policy)),
            first, last, s_first, s_last, HPX_MOVE(pred));
    }

    HPX_CXX_EXPORT template <hpx::segmented_iterator Iter,
        hpx::segmented_iterator Needle,
        typename Pred = hpx::parallel::detail::equal_to>
    Iter hpx_invoke(hpx::find_end_t tag, Iter first, Iter last, Needle s_first,
        Needle s_last, Pred pred = {})
    {
        return hpx_invoke(tag, hpx::execution::seq, first, last, s_first,
            s_last, HPX_MOVE(pred));
    }
}    // namespace hpx::segmented
