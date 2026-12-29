//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/parallel/algorithms/iteration_factors.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <ratio>
#endif

// The factors of the datapar kernels the algorithms' parts take instead of
// their element-wise loops where the backend has fast pack operations (see
// datapar_policy_takes_kernel_v), as
// hpx/parallel/algorithms/iteration_factors.hpp describes the factors of the
// algorithms, and measured as those, with the algorithm called with a builtin
// operation on contiguous doubles so that its parts take the kernel. A kernel
// compares or combines a whole pack of elements at a time and replaces the
// branch per element with one per pack, so it no longer waits for mispredicted
// branches; what remains above copy are the operations on the packs and the
// reduction or test of their results. The kernels' dispatch overloads give them
// to the algorithms through specializations of
// hpx::parallel::detail::parts_iteration_factor.
namespace hpx::experimental::iteration_factors {

    // 3: the find kernel compares a pack with the value and tests the
    // mask.
    HPX_CXX_CORE_EXPORT using find_kernel = std::ratio<3>;

    // 7/2: the adjacent_find kernel compares a pack with the pack one element
    // after it, an unaligned load, and tests the mask.
    HPX_CXX_CORE_EXPORT using adjacent_find_kernel = std::ratio<7, 2>;

    // 3: the is_sorted (is_sorted_until) kernel compares a pack with the pack
    // one element after it, an unaligned load, and tests the mask.
    HPX_CXX_CORE_EXPORT using is_sorted_kernel = std::ratio<3>;

    // 11/2: the is_heap kernel compares a pack of children with their
    // parents, loaded as one pack and each doubled by interleaving it with
    // itself.
    HPX_CXX_CORE_EXPORT using is_heap_kernel = std::ratio<11, 2>;

    // 9/2: the minmax_element kernel keeps a pack of minima and one of maxima,
    // with the positions of each, and reduces them at the end.
    HPX_CXX_CORE_EXPORT using minmax_element_kernel = std::ratio<9, 2>;

    // 7/2: the unique (unique_copy) kernel compares a pack with the pack one
    // element before it and compresses the kept lanes into the output.
    HPX_CXX_CORE_EXPORT using unique_kernel = std::ratio<7, 2>;

    // 7/2: the remove (remove_if) kernel compares a pack and compresses the
    // kept lanes to the front. (It takes about twice as long as its bytes if
    // nothing is removed.)
    HPX_CXX_CORE_EXPORT using remove_kernel = std::ratio<7, 2>;

    // 1: the reduce (transform_reduce) kernel adds each pack to one of four
    // running ones, so that it doesn't wait for the latency of the operation:
    // it takes no longer than its bytes, of one range or of two.
    HPX_CXX_CORE_EXPORT using reduce_kernel = std::ratio<1>;
}    // namespace hpx::experimental::iteration_factors
#endif
