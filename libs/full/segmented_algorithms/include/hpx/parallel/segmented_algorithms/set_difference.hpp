//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/set_operation.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::segmented {

    template <typename Iter>
    concept segmented_set_difference_iterator =
        hpx::segmented_iterator<Iter> && std::random_access_iterator<Iter>;

    /// Write the multiset difference of two sorted distributed ranges.
    /// \param policy Execution policy for the operation.
    /// \param first1 Beginning of the first sorted range.
    /// \param last1 End of the first sorted range.
    /// \param first2 Beginning of the second sorted range.
    /// \param last2 End of the second sorted range.
    /// \param dest Beginning of the distributed output range.
    /// \param comp Ordering predicate.
    /// \returns The output end, or a future holding it for a task policy.
    /// \note Transfers use bounded buffers. The comparison stage is serial
    ///       even with a parallel execution policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp = hpx::parallel::detail::less>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            segmented_set_difference_iterator<Iter1> &&
            segmented_set_difference_iterator<Iter2> &&
            segmented_set_difference_iterator<Iter3>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, Iter3> hpx_invoke(
        hpx::set_difference_t, ExPolicy&& policy, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp())
    {
        return hpx::parallel::util::get_third_element(
            hpx::parallel::detail::segmented_set_operation<
                hpx::parallel::detail::segmented_set_kind::subtract>(
                HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2,
                dest, HPX_MOVE(comp), hpx::identity_v, hpx::identity_v));
    }

    /// Write the multiset difference of two sorted distributed ranges.
    /// \returns The iterator past the last value written.
    HPX_CXX_EXPORT template <typename Iter1, typename Iter2, typename Iter3,
        typename Comp = hpx::parallel::detail::less>
        requires(segmented_set_difference_iterator<Iter1> &&
            segmented_set_difference_iterator<Iter2> &&
            segmented_set_difference_iterator<Iter3>)
    Iter3 hpx_invoke(hpx::set_difference_t, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp())
    {
        return hpx::parallel::util::get_third_element(
            hpx::parallel::detail::segmented_set_operation<
                hpx::parallel::detail::segmented_set_kind::subtract>(
                hpx::execution::seq, first1, last1, first2, last2, dest,
                HPX_MOVE(comp), hpx::identity_v, hpx::identity_v));
    }

    /// Write the ranges-style multiset difference of two sorted distributed
    /// ranges, with optional projections on each input.
    /// \returns The consumed first input and output end iterators, or a future
    ///          holding them for a task policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp = hpx::ranges::less,
        typename Proj1 = hpx::identity, typename Proj2 = hpx::identity>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            segmented_set_difference_iterator<Iter1> &&
            segmented_set_difference_iterator<Iter2> &&
            segmented_set_difference_iterator<Iter3>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        hpx::ranges::set_difference_result<Iter1, Iter3>>
    hpx_invoke(hpx::ranges::set_difference_t, ExPolicy&& policy, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp(),
        Proj1 proj1 = Proj1(), Proj2 proj2 = Proj2())
    {
        using result_type = hpx::ranges::set_difference_result<Iter1, Iter3>;
        auto result = hpx::parallel::detail::segmented_set_operation<
            hpx::parallel::detail::segmented_set_kind::subtract>(
            HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2, dest,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
        if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
        {
            return HPX_MOVE(result).then(
                hpx::launch::sync, [](auto ready) -> result_type {
                    auto full = ready.get();
                    return {HPX_MOVE(full.in1), HPX_MOVE(full.out)};
                });
        }
        else
        {
            return {HPX_MOVE(result.in1), HPX_MOVE(result.out)};
        }
    }

    /// Write the ranges-style multiset difference of two sorted distributed
    /// ranges, with optional projections on each input.
    /// \returns The consumed first input and output end iterators.
    HPX_CXX_EXPORT template <typename Iter1, typename Iter2, typename Iter3,
        typename Comp = hpx::ranges::less, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
        requires(segmented_set_difference_iterator<Iter1> &&
            segmented_set_difference_iterator<Iter2> &&
            segmented_set_difference_iterator<Iter3>)
    hpx::ranges::set_difference_result<Iter1, Iter3> hpx_invoke(
        hpx::ranges::set_difference_t, Iter1 first1, Iter1 last1, Iter2 first2,
        Iter2 last2, Iter3 dest, Comp comp = Comp(), Proj1 proj1 = Proj1(),
        Proj2 proj2 = Proj2())
    {
        auto result = hpx::parallel::detail::segmented_set_operation<
            hpx::parallel::detail::segmented_set_kind::subtract>(
            hpx::execution::seq, first1, last1, first2, last2, dest,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
        return {HPX_MOVE(result.in1), HPX_MOVE(result.out)};
    }
}    // namespace hpx::segmented
