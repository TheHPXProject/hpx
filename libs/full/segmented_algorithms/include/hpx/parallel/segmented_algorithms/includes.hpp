//  Copyright (c) 2027 Pratyksh Gupta
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/segmented_algorithms/detail/set_operation.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Comp, typename Proj1, typename Proj2>
    bool run_segmented_includes(Iter1 first1, Iter1 last1, Iter2 first2,
        Iter2 last2, Comp& comp, Proj1& proj1, Proj2& proj2)
    {
        segmented_set_input_stream<ExPolicy, Iter2> subset(first2, last2);
        if (!subset.has_value())
            return true;

        segmented_set_input_stream<ExPolicy, Iter1> superset(first1, last1);
        bool has_superset_value = superset.has_value();
        do
        {
            if (!has_superset_value ||
                std::invoke(comp, std::invoke(proj2, subset.front()),
                    std::invoke(proj1, superset.front())))
                return false;

            if (!std::invoke(comp, std::invoke(proj1, superset.front()),
                    std::invoke(proj2, subset.front())))
            {
                subset.pop();
                if (!subset.has_value())
                    return true;
            }

            superset.pop();
            has_superset_value = superset.has_value();
        } while (true);
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Comp, typename Proj1, typename Proj2>
    util::detail::algorithm_result_t<ExPolicy, bool> segmented_includes(
        ExPolicy policy, Iter1 first1, Iter1 last1, Iter2 first2, Iter2 last2,
        Comp comp, Proj1 proj1, Proj2 proj2)
    {
        using policy_type = std::decay_t<ExPolicy>;
        auto run = [first1, last1, first2, last2, comp = HPX_MOVE(comp),
                       proj1 = HPX_MOVE(proj1),
                       proj2 = HPX_MOVE(proj2)]() mutable -> bool {
            try
            {
                return run_segmented_includes<policy_type>(
                    first1, last1, first2, last2, comp, proj1, proj2);
            }
            catch (...)
            {
                hpx::parallel::util::detail::handle_local_exceptions<
                    policy_type>::call(std::current_exception());
                std::terminate();
            }
        };

        if constexpr (hpx::is_async_execution_policy_v<policy_type>)
            return hpx::async(policy.executor(), HPX_MOVE(run));
        else
            return run();
    }
}    // namespace hpx::parallel::detail

namespace hpx::segmented {

    template <typename Iter>
    concept segmented_includes_iterator =
        hpx::segmented_iterator<Iter> && std::random_access_iterator<Iter>;

    /// Return whether the first sorted distributed range includes the second.
    /// At most one bounded block from each range is held on the caller's
    /// locality; comparisons run there even for parallel policies.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Comp = hpx::parallel::detail::less>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            segmented_includes_iterator<Iter1> &&
            segmented_includes_iterator<Iter2>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, bool> hpx_invoke(
        hpx::includes_t, ExPolicy&& policy, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Comp comp = Comp())
    {
        return hpx::parallel::detail::segmented_includes(
            HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2,
            HPX_MOVE(comp), hpx::identity_v, hpx::identity_v);
    }

    /// Return whether the first sorted distributed range includes the second.
    HPX_CXX_EXPORT template <typename Iter1, typename Iter2,
        typename Comp = hpx::parallel::detail::less>
        requires(segmented_includes_iterator<Iter1> &&
            segmented_includes_iterator<Iter2>)
    bool hpx_invoke(hpx::includes_t, Iter1 first1, Iter1 last1, Iter2 first2,
        Iter2 last2, Comp comp = Comp())
    {
        return hpx::parallel::detail::segmented_includes(hpx::execution::seq,
            first1, last1, first2, last2, HPX_MOVE(comp), hpx::identity_v,
            hpx::identity_v);
    }

    /// Return whether a sorted distributed range includes another range.
    /// Projection and comparator follow hpx::ranges::includes semantics.
    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Comp = hpx::ranges::less, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
        requires(hpx::execution_policy<ExPolicy> &&
            !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
            segmented_includes_iterator<Iter1> &&
            segmented_includes_iterator<Iter2>)
    hpx::parallel::util::detail::algorithm_result_t<ExPolicy, bool> hpx_invoke(
        hpx::ranges::includes_t, ExPolicy&& policy, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Comp comp = Comp(), Proj1 proj1 = Proj1(),
        Proj2 proj2 = Proj2())
    {
        return hpx::parallel::detail::segmented_includes(
            HPX_FORWARD(ExPolicy, policy), first1, last1, first2, last2,
            HPX_MOVE(comp), HPX_MOVE(proj1), HPX_MOVE(proj2));
    }

    /// Return whether a sorted distributed range includes another range.
    HPX_CXX_EXPORT template <typename Iter1, typename Iter2,
        typename Comp = hpx::ranges::less, typename Proj1 = hpx::identity,
        typename Proj2 = hpx::identity>
        requires(segmented_includes_iterator<Iter1> &&
            segmented_includes_iterator<Iter2>)
    bool hpx_invoke(hpx::ranges::includes_t, Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Comp comp = Comp(), Proj1 proj1 = Proj1(),
        Proj2 proj2 = Proj2())
    {
        return hpx::parallel::detail::segmented_includes(hpx::execution::seq,
            first1, last1, first2, last2, HPX_MOVE(comp), HPX_MOVE(proj1),
            HPX_MOVE(proj2));
    }
}    // namespace hpx::segmented
