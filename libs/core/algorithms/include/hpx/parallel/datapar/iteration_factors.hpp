//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/parallel/algorithms/iteration_factors.hpp>

#include <ratio>

// The factors of the datapar kernels the algorithms' parts take instead of
// their element-wise loops where the backend has fast pack operations (see
// datapar_policy_takes_kernel_v), as hpx/parallel/algorithms/iteration_factors.hpp
// describes the factors of the algorithms, and measured as those, with the
// algorithm called with a builtin operation on contiguous doubles so that its
// parts take the kernel. A kernel compares or combines a whole pack of
// elements at a time and replaces the branch per element with one per pack,
// so it no longer waits for mispredicted branches. The kernels' dispatch
// overloads give them to the algorithms through specializations of
// hpx::parallel::detail::parts_iteration_factor.
namespace hpx::experimental::iteration_factors {

    // 1: the find kernel compares a pack with the value and tests the mask.
    HPX_CXX_CORE_EXPORT using find_kernel = std::ratio<1>;

    // 1: the adjacent_find kernel compares a pack with the pack one element
    // after it and tests the mask.
    HPX_CXX_CORE_EXPORT using adjacent_find_kernel = std::ratio<1>;

    // 5/4: the is_heap kernel compares a pack of children with their
    // parents, loaded as one pack and each doubled by interleaving it with
    // itself.
    HPX_CXX_CORE_EXPORT using is_heap_kernel = std::ratio<5, 4>;

    // 1: the minmax_element kernel keeps a pack of minima and one of maxima
    // and reduces them at the end.
    HPX_CXX_CORE_EXPORT using minmax_element_kernel = std::ratio<1>;

    // 1: the unique (unique_copy) kernel compares a pack with the pack one
    // element before it and compresses the kept lanes into the output.
    HPX_CXX_CORE_EXPORT using unique_kernel = std::ratio<1>;
}    // namespace hpx::experimental::iteration_factors
#endif
