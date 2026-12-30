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
    struct thrust_segment_find_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_find_object<Tag, LocalIter, Policy>, LocalIter>
    {
        constexpr thrust_segment_find_object()
          : hpx::parallel::detail::algorithm<thrust_segment_find_object,
                LocalIter>("thrust_segment_find")
        {
        }

        template <typename ExPolicy, typename Iter, typename Args>
        static Iter parallel(ExPolicy&&, Iter first, Iter last, Args&& args)
        {
            auto const found = hpx::invoke_fused(
                [&](auto&&... more_args) {
                    return algorithm_map<Tag>::invoke(Policy{}, first.base(),
                        last.base(),
                        HPX_FORWARD(decltype(more_args), more_args)...);
                },
                HPX_FORWARD(Args, args));
            return first + (found - first.base());
        }
    };

    template <typename Tag, typename Policy, typename SegIter,
        typename... MoreArgs>
    SegIter thrust_segmented_find(
        SegIter first, SegIter last, MoreArgs... more_args)
    {
        if (first == last)
        {
            return first;
        }

        using iterator_traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using local_iterator = typename iterator_traits::local_iterator;

        return hpx::parallel::detail::segmented_find(
            thrust_segment_find_object<Tag, local_iterator, Policy>(),
            hpx::execution::par, first, last,
            hpx::make_tuple(HPX_MOVE(more_args)...), std::false_type{});
    }
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename T>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::find_t, Policy&&, SegIter first, SegIter last, T val)
    {
        return detail::thrust_segmented_find<hpx::find_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_MOVE(val));
    }

    template <typename Policy, typename SegIter, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::find_if_t, Policy&&, SegIter first, SegIter last, F&& f)
    {
        return detail::thrust_segmented_find<hpx::find_if_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }

    template <typename Policy, typename SegIter, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::find_if_not_t, Policy&&, SegIter first, SegIter last, F&& f)
    {
        return detail::thrust_segmented_find<hpx::find_if_not_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }
}    // namespace hpx::thrust
