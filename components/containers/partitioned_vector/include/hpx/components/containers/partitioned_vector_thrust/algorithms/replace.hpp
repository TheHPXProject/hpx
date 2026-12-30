//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/thrust.hpp>

#include <hpx/components/containers/partitioned_vector_thrust/algorithms/for_each.hpp>

#include <type_traits>
#include <utility>

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename T>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(hpx::replace_t, Policy&&, SegIter first, SegIter last,
        T old_value, T new_value)
    {
        return detail::thrust_segmented_for_each<hpx::replace_t,
            std::decay_t<Policy>>(HPX_MOVE(first), HPX_MOVE(last),
            HPX_MOVE(old_value), HPX_MOVE(new_value));
    }

    template <typename Policy, typename SegIter, typename Pred,
        typename T>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(hpx::replace_if_t, Policy&&, SegIter first,
        SegIter last, Pred&& pred, T new_value)
    {
        return detail::thrust_segmented_for_each<hpx::replace_if_t,
            std::decay_t<Policy>>(HPX_MOVE(first), HPX_MOVE(last),
            HPX_FORWARD(Pred, pred), HPX_MOVE(new_value));
    }
}    // namespace hpx::thrust
