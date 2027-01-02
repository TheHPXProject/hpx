//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/parallel/segmented_algorithms/detail/segmented_policy.hpp>
#include <hpx/parallel/segmented_algorithms/equal.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#endif

namespace hpx::segmented {

    HPX_CXX_EXPORT template <
        hpx::parallel::detail::segmented_execution_policy InputPolicy,
        hpx::segmented_iterator Iter1, hpx::segmented_iterator Iter2,
        typename Pred = hpx::parallel::detail::equal_to>
    auto hpx_invoke(hpx::starts_with_t, InputPolicy input_policy, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Pred pred = Pred())
    {
        auto policy = parallel::detail::normalize_segmented_policy(
            HPX_MOVE(input_policy));
        using ExPolicy = decltype(policy);
        using result =
            hpx::parallel::util::detail::algorithm_result<ExPolicy, bool>;
        if (first2 == last2)
            return result::get(true);
        auto const count1 = std::distance(first1, last1);
        auto const count2 = std::distance(first2, last2);
        if (count2 > count1)
            return result::get(false);

        last1 = std::next(first1, count2);
        if constexpr (hpx::is_sequenced_execution_policy_v<ExPolicy> &&
            hpx::is_async_execution_policy_v<ExPolicy>)
        {
            return result::get(hpx::parallel::execution::async_execute(
                policy.executor(),
                [sync_policy =
                        hpx::execution::experimental::to_non_task(policy),
                    first1, last1, first2, pred = HPX_MOVE(pred)]() mutable {
                    return hpx::equal(
                        sync_policy, first1, last1, first2, HPX_MOVE(pred));
                }));
        }
        else
        {
            return hpx::equal(
                HPX_MOVE(policy), first1, last1, first2, HPX_MOVE(pred));
        }
    }

    HPX_CXX_EXPORT template <hpx::segmented_iterator Iter1,
        hpx::segmented_iterator Iter2,
        typename Pred = hpx::parallel::detail::equal_to>
    bool hpx_invoke(hpx::starts_with_t, Iter1 first1, Iter1 last1, Iter2 first2,
        Iter2 last2, Pred pred = Pred())
    {
        return hpx::starts_with(
            hpx::execution::seq, first1, last1, first2, last2, HPX_MOVE(pred));
    }
}    // namespace hpx::segmented
