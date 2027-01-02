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

    template <typename Policy>
    struct thrust_segment_is_partitioned_object
      : hpx::parallel::detail::algorithm<
            thrust_segment_is_partitioned_object<Policy>,
            hpx::parallel::detail::local_result>
    {
        constexpr thrust_segment_is_partitioned_object()
          : hpx::parallel::detail::algorithm<
                thrust_segment_is_partitioned_object,
                hpx::parallel::detail::local_result>(
                "thrust_segment_is_partitioned")
        {
        }

        template <typename ExPolicy, typename Iter, typename Pred,
            typename Proj>
        static hpx::parallel::detail::local_result parallel(
            ExPolicy&&, Iter first, Iter last, Pred&& pred, Proj&&)
        {
            static_assert(std::is_same_v<std::decay_t<Proj>, hpx::identity>);

            using value_type = typename std::iterator_traits<Iter>::value_type;

            auto const begin = first.base();
            auto const end = last.base();
            bool const first_elem =
                HPX_INVOKE(pred, static_cast<value_type>(*begin));
            bool const last_elem =
                HPX_INVOKE(pred, static_cast<value_type>(*(end - 1)));
            bool const local_res = algorithm_map<hpx::is_partitioned_t>::invoke(
                Policy{}, begin, end, HPX_FORWARD(Pred, pred));

            return {local_res, first_elem, last_elem};
        }
    };
}    // namespace hpx::thrust::detail

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename Pred>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    bool hpx_invoke(hpx::is_partitioned_t, Policy&&, SegIter first,
        SegIter last, Pred&& pred)
    {
        if (first == last)
        {
            return true;
        }

        return hpx::parallel::detail::segmented_is_partitioned(
            detail::thrust_segment_is_partitioned_object<
                std::decay_t<Policy>>(),
            hpx::execution::par, first, last, HPX_FORWARD(Pred, pred),
            hpx::identity_v, std::false_type{});
    }
}    // namespace hpx::thrust
