//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/thrust.hpp>

#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::thrust::detail {

    template <typename T, typename Policy>
    struct thrust_segment_reduce_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_reduce_object<T, Policy>, T>
    {
        constexpr thrust_segment_reduce_object()
          : hpx::parallel::detail::algorithm<thrust_segment_reduce_object, T>(
                "thrust_segment_reduce")
        {
        }

        template <typename ExPolicy, typename Iter, typename Reduce>
        static T parallel(ExPolicy&&, Iter first, Iter last, Reduce&& red_op)
        {
            auto const end = last.base() - 1;
            T seed = static_cast<T>(*end);
            return static_cast<T>(
                algorithm_map<hpx::reduce_t>::invoke(Policy{}, first.base(),
                    end, HPX_MOVE(seed), HPX_FORWARD(Reduce, red_op)));
        }
    };

    template <typename Policy, typename SegIter, typename T, typename F>
    T thrust_segmented_reduce(SegIter first, SegIter last, T init, F&& f)
    {
        if (first == last)
        {
            return init;
        }

        return hpx::parallel::detail::segmented_reduce(
            thrust_segment_reduce_object<T, Policy>(), hpx::execution::par,
            first, last, HPX_MOVE(init), HPX_FORWARD(F, f), std::false_type{});
    }
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename T, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    T hpx_invoke(
        hpx::reduce_t, Policy&&, SegIter first, SegIter last, T init, F&& f)
    {
        return detail::thrust_segmented_reduce<std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_MOVE(init), HPX_FORWARD(F, f));
    }

    template <typename Policy, typename SegIter, typename T>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    T hpx_invoke(hpx::reduce_t, Policy&&, SegIter first, SegIter last, T init)
    {
        return detail::thrust_segmented_reduce<std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_MOVE(init), std::plus<>{});
    }

    template <typename Policy, typename SegIter>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    typename std::iterator_traits<SegIter>::value_type hpx_invoke(
        hpx::reduce_t, Policy&&, SegIter first, SegIter last)
    {
        using value_type = typename std::iterator_traits<SegIter>::value_type;

        return detail::thrust_segmented_reduce<std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), value_type{}, std::plus<>{});
    }
}    // namespace hpx::thrust
