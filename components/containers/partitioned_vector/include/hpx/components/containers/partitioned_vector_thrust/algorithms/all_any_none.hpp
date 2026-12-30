//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/thrust.hpp>

#include <type_traits>
#include <utility>

namespace hpx::thrust::detail {

    template <typename Tag, typename Policy>
    struct thrust_segment_all_any_none_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_all_any_none_object<Tag, Policy>, bool>
    {
        constexpr thrust_segment_all_any_none_object()
          : hpx::parallel::detail::algorithm<
                thrust_segment_all_any_none_object, bool>(
                "thrust_segment_all_any_none")
        {
        }

        template <typename ExPolicy, typename Iter, typename Args,
            typename Proj>
        static bool parallel(
            ExPolicy&&, Iter first, Iter last, Args&& args, Proj&&)
        {
            return hpx::invoke_fused(
                [&](auto&&... more_args) {
                    return algorithm_map<Tag>::invoke(Policy{}, first.base(),
                        last.base(),
                        HPX_FORWARD(decltype(more_args), more_args)...);
                },
                HPX_FORWARD(Args, args));
        }
    };

    template <typename Tag, typename Policy, typename SegIter, typename F>
    bool thrust_segmented_all_any_none(SegIter first, SegIter last, F&& f)
    {
        using algo = thrust_segment_all_any_none_object<Tag, Policy>;
        if constexpr (std::is_same_v<Tag, hpx::all_of_t>)
        {
            return hpx::parallel::detail::segmented_all_of(algo(),
                hpx::execution::par, first, last,
                hpx::make_tuple(HPX_FORWARD(F, f)), hpx::identity_v,
                std::false_type{});
        }
        else if constexpr (std::is_same_v<Tag, hpx::any_of_t>)
        {
            return hpx::parallel::detail::segmented_any_of(algo(),
                hpx::execution::par, first, last,
                hpx::make_tuple(HPX_FORWARD(F, f)), hpx::identity_v,
                std::false_type{});
        }
        else
        {
            return hpx::parallel::detail::segmented_none_of(algo(),
                hpx::execution::par, first, last,
                hpx::make_tuple(HPX_FORWARD(F, f)), hpx::identity_v,
                std::false_type{});
        }
    }
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    bool hpx_invoke(
        hpx::all_of_t, Policy&&, SegIter first, SegIter last, F&& f)
    {
        return detail::thrust_segmented_all_any_none<hpx::all_of_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }

    template <typename Policy, typename SegIter, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    bool hpx_invoke(
        hpx::any_of_t, Policy&&, SegIter first, SegIter last, F&& f)
    {
        return detail::thrust_segmented_all_any_none<hpx::any_of_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }

    template <typename Policy, typename SegIter, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    bool hpx_invoke(
        hpx::none_of_t, Policy&&, SegIter first, SegIter last, F&& f)
    {
        return detail::thrust_segmented_all_any_none<hpx::none_of_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }
}    // namespace hpx::thrust
