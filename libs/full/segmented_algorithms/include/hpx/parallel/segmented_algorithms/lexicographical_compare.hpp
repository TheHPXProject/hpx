//  Copyright (c) 2027 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/segmented_algorithms/detail/segmented_policy.hpp>
#include <hpx/parallel/segmented_algorithms/equal.hpp>
#include <hpx/parallel/segmented_algorithms/mismatch.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <utility>
#endif

namespace hpx::parallel::detail {

    template <typename Compare>
    struct equivalent_under
    {
        Compare comp;

        template <typename T, typename U>
        auto operator()(T&& lhs, U&& rhs)
        {
            return !hpx::invoke(comp, lhs, rhs) && !hpx::invoke(comp, rhs, lhs);
        }

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & comp;
        }
    };

    template <typename Policy, typename Iter1, typename Iter2, typename Compare>
    bool segmented_lexicographical_compare(Policy policy, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Compare comp)
    {
        auto const n1 = std::distance(first1, last1);
        auto const n2 = std::distance(first2, last2);
        auto const count = n1 < n2 ? n1 : n2;
        if (count == 0)
            return n1 < n2;

        // Leave the last common pair out of mismatch. This keeps even a
        // mismatch at the very end within two comparisons per common element.
        auto const tail = std::next(first1, count - 1);
        auto [a, b] = hpx::mismatch(
            policy, first1, tail, first2, equivalent_under<Compare>{comp});

        // Compare only the deciding pair on its owner. If all earlier pairs
        // are equivalent and the left range is shorter, a tie also wins.
        if (a == tail && n1 < n2)
            return !hpx::equal(policy, b, std::next(b), a, HPX_MOVE(comp));

        return hpx::equal(policy, a, std::next(a), b, HPX_MOVE(comp));
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    /// Compare two segmented ranges in lexicographical order.
    HPX_CXX_EXPORT template <
        hpx::parallel::detail::segmented_execution_policy InputPolicy,
        hpx::segmented_iterator Iter1, hpx::segmented_iterator Iter2,
        typename Compare = hpx::parallel::detail::less>
    auto hpx_invoke(hpx::lexicographical_compare_t, InputPolicy input_policy,
        Iter1 first1, Iter1 last1, Iter2 first2, Iter2 last2, Compare comp = {})
    {
        auto policy = parallel::detail::normalize_segmented_policy(
            HPX_MOVE(input_policy));
        using Policy = decltype(policy);
        auto compare = [=, comp = HPX_MOVE(comp)]() mutable {
            return parallel::detail::segmented_lexicographical_compare(
                hpx::execution::experimental::to_non_task(policy), first1,
                last1, first2, last2, HPX_MOVE(comp));
        };
        if constexpr (hpx::is_async_execution_policy_v<Policy>)
            return hpx::parallel::execution::async_execute(
                policy.executor(), HPX_MOVE(compare));
        else
            return compare();
    }

    /// Compare two segmented ranges using the sequenced policy.
    HPX_CXX_EXPORT template <hpx::segmented_iterator Iter1,
        hpx::segmented_iterator Iter2,
        typename Compare = hpx::parallel::detail::less>
    bool hpx_invoke(hpx::lexicographical_compare_t tag, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Compare comp = {})
    {
        return hpx_invoke(tag, hpx::execution::seq, first1, last1, first2,
            last2, HPX_MOVE(comp));
    }
}    // namespace hpx::segmented
