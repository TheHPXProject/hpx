//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/set_operation.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <utility>
#endif

namespace hpx::segmented {

    namespace detail {
        template <typename Iter>
        concept set_intersection_iterator =
            hpx::segmented_iterator<Iter> && std::random_access_iterator<Iter>;
    }    // namespace detail

    /// \brief Intersect sorted segmented ranges into a segmented destination.
    ///
    /// The destination must have room for the smaller input, and must not
    /// overlap either input. The implementation transfers bounded blocks and
    /// compares them serially on the calling locality. The parallel policy
    /// does not parallelize comparison. An exception after output begins can
    /// leave the destination partially written.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp = hpx::parallel::detail::less>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            detail::set_intersection_iterator<Iter1> &&
            detail::set_intersection_iterator<Iter2> &&
            detail::set_intersection_iterator<Iter3>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, Iter3> hpx_invoke(
        hpx::set_intersection_t, ExPolicy&& policy, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp())
    {
        return hpx::parallel::util::get_third_element(
            hpx::parallel::detail::segmented_set_operation<
                hpx::parallel::detail::segmented_set_kind::intersect>(
                HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2,
                dest, HPX_MOVE(comp), hpx::identity_v, hpx::identity_v));
    }

    /// \brief Intersect sorted segmented ranges with sequenced execution.
    HPX_CXX_EXPORT template <typename Iter1, typename Iter2, typename Iter3,
        typename Comp = hpx::parallel::detail::less>
        requires(detail::set_intersection_iterator<Iter1> &&
            detail::set_intersection_iterator<Iter2> &&
            detail::set_intersection_iterator<Iter3>)
    Iter3 hpx_invoke(hpx::set_intersection_t, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp())
    {
        return hpx::parallel::util::get_third_element(
            hpx::parallel::detail::segmented_set_operation<
                hpx::parallel::detail::segmented_set_kind::intersect>(
                hpx::execution::seq, first1, last1, first2, last2, dest,
                HPX_MOVE(comp), hpx::identity_v, hpx::identity_v));
    }

    /// \brief Intersect segmented ranges with range projections.
    ///
    /// Returns the ends of both input ranges and the end of the written
    /// destination range. The destination must have room for the smaller input.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Iter3, typename Comp = hpx::ranges::less,
        typename Proj1 = hpx::identity, typename Proj2 = hpx::identity>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            detail::set_intersection_iterator<Iter1> &&
            detail::set_intersection_iterator<Iter2> &&
            detail::set_intersection_iterator<Iter3>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy,
        hpx::ranges::set_intersection_result<Iter1, Iter2, Iter3>>
    hpx_invoke(hpx::ranges::set_intersection_t, ExPolicy&& policy, Iter1 first1,
        Iter1 last1, Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp(),
        Proj1 proj1 = Proj1(), Proj2 proj2 = Proj2())
    {
        return hpx::parallel::detail::segmented_set_operation<
            hpx::parallel::detail::segmented_set_kind::intersect>(
            HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2, dest,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
    }

    /// \brief Intersect segmented ranges with projections and no policy.
    HPX_CXX_EXPORT template <typename Iter1, typename Iter2, typename Iter3,
        typename Comp = hpx::ranges::less, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
        requires(detail::set_intersection_iterator<Iter1> &&
            detail::set_intersection_iterator<Iter2> &&
            detail::set_intersection_iterator<Iter3>)
    hpx::ranges::set_intersection_result<Iter1, Iter2, Iter3> hpx_invoke(
        hpx::ranges::set_intersection_t, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Iter3 dest, Comp comp = Comp(),
        Proj1 proj1 = Proj1(), Proj2 proj2 = Proj2())
    {
        return hpx::parallel::detail::segmented_set_operation<
            hpx::parallel::detail::segmented_set_kind::intersect>(
            hpx::execution::seq, first1, last1, first2, last2, dest,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
    }
}    // namespace hpx::segmented
