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
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/thrust.hpp>

#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::thrust::detail {

    template <typename Tag, typename Result, typename Policy>
    struct thrust_segment_count_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_count_object<Tag, Result, Policy>, Result>
    {
        constexpr thrust_segment_count_object()
          : hpx::parallel::detail::algorithm<thrust_segment_count_object,
                Result>("thrust_segment_count")
        {
        }

        template <typename ExPolicy, typename Iter, typename Args,
            typename Proj>
        static Result parallel(
            ExPolicy&&, Iter first, Iter last, Args&& args, Proj&&)
        {
            return static_cast<Result>(hpx::invoke_fused(
                [&](auto&&... more_args) {
                    return algorithm_map<Tag>::invoke(Policy{}, first.base(),
                        last.base(),
                        HPX_FORWARD(decltype(more_args), more_args)...);
                },
                HPX_FORWARD(Args, args)));
        }
    };

    template <typename Tag, typename Policy, typename SegIter,
        typename... MoreArgs>
    typename std::iterator_traits<SegIter>::difference_type
    thrust_segmented_count(SegIter first, SegIter last, MoreArgs... more_args)
    {
        using difference_type =
            typename std::iterator_traits<SegIter>::difference_type;

        if (first == last)
        {
            return difference_type();
        }

        using algo = thrust_segment_count_object<Tag, difference_type, Policy>;
        if constexpr (std::is_same_v<Tag, hpx::count_if_t>)
        {
            return hpx::parallel::detail::segmented_count_if(algo(),
                hpx::execution::par, first, last,
                hpx::make_tuple(HPX_MOVE(more_args)...), hpx::identity_v,
                std::false_type{});
        }
        else
        {
            return hpx::parallel::detail::segmented_count(algo(),
                hpx::execution::par, first, last,
                hpx::make_tuple(HPX_MOVE(more_args)...), hpx::identity_v,
                std::false_type{});
        }
    }
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename T>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    typename std::iterator_traits<SegIter>::difference_type hpx_invoke(
        hpx::count_t, Policy&&, SegIter first, SegIter last, T value)
    {
        return detail::thrust_segmented_count<hpx::count_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_MOVE(value));
    }

    template <typename Policy, typename SegIter, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    typename std::iterator_traits<SegIter>::difference_type hpx_invoke(
        hpx::count_if_t, Policy&&, SegIter first, SegIter last, F&& f)
    {
        return detail::thrust_segmented_count<hpx::count_if_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }
}    // namespace hpx::thrust
