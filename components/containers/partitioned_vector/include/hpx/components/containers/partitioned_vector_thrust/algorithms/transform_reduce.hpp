//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/thrust.hpp>

#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::thrust::detail {

    template <typename T, typename Policy>
    struct thrust_segment_transform_reduce_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_transform_reduce_object<T, Policy>, T>
    {
        constexpr thrust_segment_transform_reduce_object()
          : hpx::parallel::detail::algorithm<
                thrust_segment_transform_reduce_object, T>(
                "thrust_segment_transform_reduce")
        {
        }

        template <typename ExPolicy, typename Iter, typename Reduce,
            typename Convert>
        static T parallel(ExPolicy&&, Iter first, Iter last, Reduce&& red_op,
            Convert&& conv_op)
        {
            using value_type = typename std::iterator_traits<Iter>::value_type;

            auto const end = last.base() - 1;
            auto const last_value = static_cast<value_type>(*end);
            T seed = static_cast<T>(HPX_INVOKE(conv_op, last_value));
            return static_cast<T>(
                algorithm_map<hpx::transform_reduce_t>::invoke(Policy{},
                    first.base(), end, HPX_FORWARD(Convert, conv_op),
                    HPX_MOVE(seed), HPX_FORWARD(Reduce, red_op)));
        }
    };
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename T,
        typename Reduce, typename Convert>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    std::decay_t<T> hpx_invoke(hpx::transform_reduce_t, Policy&&,
        SegIter first, SegIter last, T&& init, Reduce&& red_op,
        Convert&& conv_op)
    {
        using init_type = std::decay_t<T>;

        if (first == last)
        {
            return init_type(HPX_FORWARD(T, init));
        }

        return hpx::parallel::detail::segmented_transform_reduce(
            detail::thrust_segment_transform_reduce_object<init_type,
                std::decay_t<Policy>>(),
            hpx::execution::par, first, last, init_type(HPX_FORWARD(T, init)),
            HPX_FORWARD(Reduce, red_op), HPX_FORWARD(Convert, conv_op),
            std::false_type{});
    }
}    // namespace hpx::thrust
