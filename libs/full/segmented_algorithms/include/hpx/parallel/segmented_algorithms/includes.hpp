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
#include <algorithm>
#include <exception>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    template <typename Input1, typename Input2, typename Comp, typename Proj1,
        typename Proj2>
    bool compare_segmented_includes(Input1& superset, Input2& subset,
        Comp& comp, Proj1& proj1, Proj2& proj2)
    {
        if (!subset.has_value())
            return true;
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
    bool run_segmented_includes(Iter1 first1, Iter1 last1, Iter2 first2,
        Iter2 last2, Comp& comp, Proj1& proj1, Proj2& proj2)
    {
        segmented_set_input_stream<ExPolicy, Iter1> superset(first1, last1);
        segmented_set_input_stream<ExPolicy, Iter2> subset(first2, last2);
        return compare_segmented_includes(superset, subset, comp, proj1, proj2);
    }

    template <typename ExPolicy, typename Iter1, typename Iter2, typename Comp,
        typename Proj1, typename Proj2>
    struct segmented_includes_piece_worker
    {
        using local1 = typename hpx::traits::segmented_iterator_traits<
            Iter1>::local_iterator;
        using local2 = typename hpx::traits::segmented_iterator_traits<
            Iter2>::local_iterator;
        using input1_type = std::vector<partition_range<local1>>;
        using input2_type = std::vector<partition_range<local2>>;
        using comp_type = Comp;
        using proj1_type = Proj1;
        using proj2_type = Proj2;

        static bool call(input1_type first, input2_type second, Comp comp,
            Proj1 proj1, Proj2 proj2)
        {
            segmented_set_input_stream<ExPolicy, Iter1> superset(
                HPX_MOVE(first));
            segmented_set_input_stream<ExPolicy, Iter2> subset(
                HPX_MOVE(second));
            return compare_segmented_includes(
                superset, subset, comp, proj1, proj2);
        }
    };

    HPX_CXX_EXPORT template <typename Worker>
    struct segmented_includes_piece_action
      : hpx::actions::make_action<
            bool (*)(typename Worker::input1_type, typename Worker::input2_type,
                typename Worker::comp_type, typename Worker::proj1_type,
                typename Worker::proj2_type),
            &Worker::call, segmented_includes_piece_action<Worker>>::type
    {
    };

    template <typename ExPolicy, typename Iter1, typename Iter2, typename Comp,
        typename Proj1, typename Proj2>
    bool run_distributed_segmented_includes(Iter1 first1, Iter1 last1,
        Iter2 first2, Iter2 last2, Comp& comp, Proj1& proj1, Proj2& proj2)
    {
        if (first2 == last2)
            return true;
        if (first1 == last1)
            return false;

        using worker = segmented_includes_piece_worker<ExPolicy, Iter1, Iter2,
            Comp, Proj1, Proj2>;
        using action = segmented_includes_piece_action<worker>;
        auto const cuts = make_segmented_set_cuts<ExPolicy>(
            first1, last1, first2, last2, comp, proj1, proj2);
        constexpr std::size_t window = 8;
        std::vector<hpx::future<bool>> pending;
        pending.reserve(window);
        bool included = true;
        auto finish = [&]() {
            auto results = get_capture_results<ExPolicy>(HPX_MOVE(pending));
            pending.clear();
            return std::find(results.begin(), results.end(), false) ==
                results.end();
        };
        hpx::detail::try_catch_exception_ptr(
            [&] {
                for (std::size_t i = 1; i != cuts.size() && included; ++i)
                {
                    auto const& previous = cuts[i - 1];
                    auto const& next = cuts[i];
                    if (previous.second == next.second)
                        continue;
                    segmented_set_piece<Iter1, Iter2> piece{
                        make_partition_ranges(first1 +
                                static_cast<std::ptrdiff_t>(previous.first),
                            first1 + static_cast<std::ptrdiff_t>(next.first)),
                        make_partition_ranges(first2 +
                                static_cast<std::ptrdiff_t>(previous.second),
                            first2 + static_cast<std::ptrdiff_t>(next.second)),
                        hpx::invalid_id};
                    piece.locality = choose_segmented_set_locality(piece);
                    pending.push_back(hpx::async(action{}, piece.locality,
                        HPX_MOVE(piece.input1), HPX_MOVE(piece.input2), comp,
                        proj1, proj2));
                    if (pending.size() == window)
                        included = finish();
                }
                if (included && !pending.empty())
                    included = finish();
            },
            [&](std::exception_ptr ep) {
                wait_for_started(pending);
                std::rethrow_exception(HPX_MOVE(ep));
            });
        return included;
    }

    HPX_CXX_EXPORT template <typename ExPolicy, typename Iter1, typename Iter2,
        typename Comp, typename Proj1, typename Proj2>
    util::detail::algorithm_result_t<ExPolicy, bool> segmented_includes(
        ExPolicy policy, Iter1 first1, Iter1 last1, Iter2 first2, Iter2 last2,
        Comp comp, Proj1 proj1, Proj2 proj2)
    {
        using policy_type = std::decay_t<ExPolicy>;
        auto run = [policy, first1, last1, first2, last2, comp = HPX_MOVE(comp),
                       proj1 = HPX_MOVE(proj1),
                       proj2 = HPX_MOVE(proj2)]() mutable -> bool {
            try
            {
                using parameters_type =
                    typename policy_type::executor_parameters_type;
                using executor_type = typename policy_type::executor_type;
                hpx::parallel::util::detail::scoped_executor_parameters_ref<
                    parameters_type, executor_type>
                    scoped_params(policy.parameters(), policy.executor());

                if constexpr (std::is_empty_v<Comp> &&
                    std::is_trivially_copyable_v<Comp> &&
                    std::is_empty_v<Proj1> &&
                    std::is_trivially_copyable_v<Proj1> &&
                    std::is_empty_v<Proj2> &&
                    std::is_trivially_copyable_v<Proj2>)
                {
                    return run_distributed_segmented_includes<policy_type>(
                        first1, last1, first2, last2, comp, proj1, proj2);
                }
                else
                {
                    return run_segmented_includes<policy_type>(
                        first1, last1, first2, last2, comp, proj1, proj2);
                }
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
    /// Sorted ranges are cut at matching keys. Independent comparisons run
    /// on data-owning localities and stop after the first missing group.
    /// Stateful comparators or projections use a bounded caller-local scan.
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
