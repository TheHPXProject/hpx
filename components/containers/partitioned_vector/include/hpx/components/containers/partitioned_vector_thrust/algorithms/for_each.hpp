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

    template <typename Tag, typename LocalIter, typename Policy>
    struct thrust_segment_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_object<Tag, LocalIter, Policy>, LocalIter>
    {
        constexpr thrust_segment_object()
          : hpx::parallel::detail::algorithm<thrust_segment_object, LocalIter>(
                "thrust_segment")
        {
        }

        template <typename ExPolicy, typename Iter, typename Args,
            typename Proj>
        static Iter parallel(
            ExPolicy&&, Iter first, Iter last, Args&& args, Proj&&)
        {
            hpx::invoke_fused(
                [&](auto&&... more_args) {
                    algorithm_map<Tag>::invoke(Policy{}, first.base(),
                        last.base(),
                        HPX_FORWARD(decltype(more_args), more_args)...);
                },
                HPX_FORWARD(Args, args));
            return last;
        }
    };

    template <typename Tag, typename Policy, typename SegIter,
        typename... MoreArgs>
    SegIter thrust_segmented_for_each(
        SegIter first, SegIter last, MoreArgs... more_args)
    {
        if (first == last)
        {
            return first;
        }

        using iterator_traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using local_iterator = typename iterator_traits::local_iterator;

        hpx::parallel::detail::segmented_for_each(
            thrust_segment_object<Tag, local_iterator, Policy>(),
            hpx::execution::par, first, last,
            hpx::make_tuple(HPX_MOVE(more_args)...), hpx::identity_v,
            std::false_type{});
        return last;
    }
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::for_each_t, Policy&&, SegIter first, SegIter last, F&& f)
    {
        return detail::thrust_segmented_for_each<hpx::for_each_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }

    template <typename Policy, typename SegIter, typename Size,
        typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::for_each_n_t, Policy&&, SegIter first, Size count, F&& f)
    {
        if (hpx::parallel::detail::is_negative(count))
        {
            return first;
        }

        SegIter last = first;
        hpx::parallel::detail::advance(last, count);

        return detail::thrust_segmented_for_each<hpx::for_each_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }
}    // namespace hpx::thrust
