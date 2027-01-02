//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/parallel/algorithms/iteration_factors.hpp>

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
// hpx::parallel::detail::parts_iteration_cost.
namespace hpx::experimental::iteration_factors {

    // 1: the find kernel compares a pack with the value and tests the mask.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost find_kernel{
        .bytes_factor = detail::factor_or("find_kernel", {1, 1})};

    // 1: the adjacent_find kernel compares a pack with the pack one element
    // after it, an unaligned load, and tests the mask.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost adjacent_find_kernel{
        .bytes_factor = detail::factor_or("adjacent_find_kernel", {1, 1})};

    // 1: the is_sorted (is_sorted_until) kernel compares a pack with the pack
    // one element after it, an unaligned load, and tests the mask.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost is_sorted_kernel{
        .bytes_factor = detail::factor_or("is_sorted_kernel", {1, 1})};

    // 3/2: the is_heap kernel compares a pack of children with their
    // parents, loaded as one pack and each doubled by interleaving it with
    // itself.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost is_heap_kernel{
        .bytes_factor = detail::factor_or("is_heap_kernel", {3, 2})};

    // 1: the minmax_element kernel keeps a pack of minima and one of maxima,
    // with the positions of each, and reduces them at the end.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost minmax_element_kernel{
        .bytes_factor = detail::factor_or("minmax_element_kernel", {1, 1})};

    // 1: the unique (unique_copy) kernel compares a pack with the pack one
    // element before it and compresses the kept lanes into the output.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost unique_kernel{
        .bytes_factor = detail::factor_or("unique_kernel", {1, 1})};

    // 1: the remove (remove_if) kernel compares a pack and compresses the
    // kept lanes to the front.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost remove_kernel{
        .bytes_factor = detail::factor_or("remove_kernel", {1, 1})};

    // 1: the reduce (transform_reduce) kernel adds each pack to one of four
    // running ones, so that it doesn't wait for the latency of the operation:
    // it takes no longer than its bytes, of one range or of two.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost reduce_kernel{
        .bytes_factor = detail::factor_or("reduce_kernel", {1, 1})};

    // 5: the reduce_deterministic kernel reads a block of elements twice, for
    // their largest absolute value and to add each pack to the three parts of
    // an accumulator, which takes a dozen operations.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost
        reduce_deterministic_kernel{.bytes_factor = detail::factor_or(
                                        "reduce_deterministic_kernel", {5, 1})};
}    // namespace hpx::experimental::iteration_factors
#endif
