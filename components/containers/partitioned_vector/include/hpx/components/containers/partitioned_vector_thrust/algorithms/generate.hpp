//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/segmented_algorithms.hpp>
#include <hpx/modules/thrust.hpp>

#include <hpx/components/containers/partitioned_vector/partitioned_vector_decl.hpp>
#include <hpx/components/containers/partitioned_vector_thrust/partitioned_vector_thrust_component_decl.hpp>
#include <hpx/components/containers/partitioned_vector_thrust/algorithms/for_each.hpp>

#include <type_traits>
#include <utility>

namespace hpx::thrust {

    template <typename Policy, typename SegIter, typename F>
        requires(
            thrust_execution_policy<Policy> && hpx::segmented_iterator<SegIter>)
    SegIter hpx_invoke(
        hpx::generate_t, Policy&&, SegIter first, SegIter last, F&& f)
    {
        return detail::thrust_segmented_for_each<hpx::generate_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }

    template <typename Policy, typename U, typename Alloc,
        typename Size, typename F>
        requires(thrust_execution_policy<Policy> && std::is_integral_v<Size>)
    hpx::segmented::vector_iterator<U, ::thrust::device_vector<U, Alloc>>
    hpx_invoke(hpx::generate_n_t, Policy&&,
        hpx::segmented::vector_iterator<U, ::thrust::device_vector<U, Alloc>>
            first,
        Size count, F&& f)
    {
        using SegIter = hpx::segmented::vector_iterator<U,
            ::thrust::device_vector<U, Alloc>>;

        if (hpx::parallel::detail::is_negative(count))
        {
            return first;
        }

        SegIter last = first;
        hpx::parallel::detail::advance(last, count);

        return detail::thrust_segmented_for_each<hpx::generate_t,
            std::decay_t<Policy>>(
            HPX_MOVE(first), HPX_MOVE(last), HPX_FORWARD(F, f));
    }
}    // namespace hpx::thrust
