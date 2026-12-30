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

#include <thrust/sort.h>

#include <type_traits>
#include <utility>

namespace hpx::thrust::detail {

    template <typename LocalIter, typename Policy>
    struct thrust_segment_is_sorted_until_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_is_sorted_until_object<LocalIter, Policy>,
            LocalIter>
    {
        constexpr thrust_segment_is_sorted_until_object()
          : hpx::parallel::detail::algorithm<
                thrust_segment_is_sorted_until_object, LocalIter>(
                "thrust_segment_is_sorted_until")
        {
        }

        template <typename ExPolicy, typename Iter, typename Pred,
            typename Proj>
        static Iter parallel(
            ExPolicy&&, Iter first, Iter last, Pred&& pred, Proj&&)
        {
            static_assert(std::is_same_v<std::decay_t<Proj>, hpx::identity>);

            auto const begin = first.base();
            auto const found = ::thrust::is_sorted_until(
                Policy{}.get(), begin, last.base(), HPX_FORWARD(Pred, pred));
            return first + (found - begin);
        }
    };
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter,
        typename Pred = hpx::parallel::detail::less>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    bool hpx_invoke(hpx::is_sorted_t, Policy&&, SegIter first, SegIter last,
        Pred&& pred = Pred())
    {
        if (first == last)
        {
            return true;
        }

        using iterator_traits = hpx::traits::segmented_iterator_traits<SegIter>;
        using local_iterator = typename iterator_traits::local_iterator;

        return hpx::parallel::detail::segmented_is_sorted_until(
                   detail::thrust_segment_is_sorted_until_object<local_iterator,
                       std::decay_t<Policy>>(),
                   hpx::execution::par, first, last, HPX_FORWARD(Pred, pred),
                   hpx::identity_v, std::false_type{}) == last;
    }
}    // namespace hpx::thrust
