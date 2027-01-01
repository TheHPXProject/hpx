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

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::segmented {
    template <typename Iter>
    concept segmented_set_symmetric_difference_iterator =
        hpx::segmented_iterator<Iter> && std::random_access_iterator<Iter>;

    /// Return the symmetric difference of two sorted distributed ranges in a distributed
    /// destination. Input and output transfers are bounded; comparisons run
    /// on one locality even for a parallel policy.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp = hpx::parallel::detail::less>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            segmented_set_symmetric_difference_iterator<Iter1> &&
            segmented_set_symmetric_difference_iterator<Iter2> &&
            segmented_set_symmetric_difference_iterator<Iter3>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, Iter3> hpx_invoke(
        hpx::set_symmetric_difference_t, ExPolicy&& policy, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp())
    {
        return hpx::parallel::util::get_third_element(
            hpx::parallel::detail::segmented_set_operation<
                hpx::parallel::detail::segmented_set_kind::symmetric_subtract>(
                HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2,
                dest, HPX_MOVE(comp), hpx::identity_v, hpx::identity_v));
    }

    /// Return the symmetric difference of two sorted distributed ranges.
    HPX_CXX_EXPORT template <typename Iter1, typename Iter2, typename Iter3,
        typename Comp = hpx::parallel::detail::less>
        requires(segmented_set_symmetric_difference_iterator<Iter1> &&
            segmented_set_symmetric_difference_iterator<Iter2> &&
            segmented_set_symmetric_difference_iterator<Iter3>)
    Iter3 hpx_invoke(hpx::set_symmetric_difference_t, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp())
    {
        return hpx::parallel::util::get_third_element(
            hpx::parallel::detail::segmented_set_operation<
                hpx::parallel::detail::segmented_set_kind::symmetric_subtract>(
                hpx::execution::seq, first1, last1, first2, last2, dest,
                HPX_MOVE(comp), hpx::identity_v, hpx::identity_v));
    }

    /// Return the ranges-style symmetric-difference result for distributed inputs and output.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp = hpx::ranges::less,
        typename Proj1 = hpx::identity, typename Proj2 = hpx::identity>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            segmented_set_symmetric_difference_iterator<Iter1> &&
            segmented_set_symmetric_difference_iterator<Iter2> &&
            segmented_set_symmetric_difference_iterator<Iter3>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        hpx::ranges::set_symmetric_difference_result<Iter1, Iter2, Iter3>>
    hpx_invoke(hpx::ranges::set_symmetric_difference_t, ExPolicy&& policy,
        Iter1 first1, Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest,
        Comp comp = Comp(), Proj1 proj1 = Proj1(), Proj2 proj2 = Proj2())
    {
        return hpx::parallel::detail::segmented_set_operation<
            hpx::parallel::detail::segmented_set_kind::symmetric_subtract>(
            HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2, dest,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
    }

    /// Return the ranges-style symmetric-difference result for distributed inputs and output.
    HPX_CXX_EXPORT template <typename Iter1, typename Iter2, typename Iter3,
        typename Comp = hpx::ranges::less, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
        requires(segmented_set_symmetric_difference_iterator<Iter1> &&
            segmented_set_symmetric_difference_iterator<Iter2> &&
            segmented_set_symmetric_difference_iterator<Iter3>)
    hpx::ranges::set_symmetric_difference_result<Iter1, Iter2, Iter3>
    hpx_invoke(hpx::ranges::set_symmetric_difference_t, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp(),
        Proj1 proj1 = Proj1(), Proj2 proj2 = Proj2())
    {
        return hpx::parallel::detail::segmented_set_operation<
            hpx::parallel::detail::segmented_set_kind::symmetric_subtract>(
            hpx::execution::seq, first1, last1, first2, last2, dest,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
    }
}    // namespace hpx::segmented
