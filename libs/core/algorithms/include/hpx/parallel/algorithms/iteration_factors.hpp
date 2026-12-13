//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <ratio>

// The factors of the iterations of the algorithms: what an iteration takes on
// one core over the run time of the bytes of the elements it reads and writes
// (see task_size_of_iteration_with and iteration_memory_task_size), for a
// builtin operation or comparison on builtin elements. Each is the time per
// byte of the algorithm's loop over that of copy, measured on one core from
// memory (1 M and 4 M doubles) with
// libs/core/algorithms/tests/performance/task_size_single_loop.cpp
// (--per_element), the sorts with benchmark_sort.cpp for uniformly
// distributed keys, and rounded to a simple ratio; one within about 25
// percent of 1 is 1 (a smaller factor gained nothing measurable). A factor
// above 1 comes from work for an element that depends on the result of the
// operation: a branch on the element's value, which mispredicts on unordered
// data, and the loads or stores that wait for it. The algorithms use them
// from here, and so do the tuning tools, which time loops by the work HPX
// estimates for them.
namespace hpx::experimental::iteration_factors {

    // An iteration that takes the time of its bytes: copy, transform,
    // for_each, fill and the others without a factor of their own.
    HPX_CXX_CORE_EXPORT using memory_bound = std::ratio<1>;

    // 3/2: count and count_if compare each element with the value (or call
    // the predicate) and add to a counter. The comparison and the add depend
    // on the element, but nothing waits for them except the next add: the
    // loop takes half as long again as its bytes.
    HPX_CXX_CORE_EXPORT using count = std::ratio<3, 2>;

    // 3/2: find and find_last compare each element with the value and stop
    // at the first match. The branch is not taken until the match, so it
    // predicts well: the loop takes half as long again as its bytes.
    HPX_CXX_CORE_EXPORT using find = std::ratio<3, 2>;

    // 3/2: replace (replace_if, replace_copy, replace_copy_if) compares each
    // element with the old value and writes the new one where it matches. The
    // write does not wait on a branch: the loop takes half as long again as
    // its bytes.
    HPX_CXX_CORE_EXPORT using replace = std::ratio<3, 2>;

    // 3/2: a reduction step combines each element with the running value. Each
    // step waits for the one before it through that value: the loop takes
    // half as long again as its bytes.
    HPX_CXX_CORE_EXPORT using reduce = std::ratio<3, 2>;

    // 3: remove (remove_if) compares each element and moves it only if it
    // is kept. The branch on the comparison mispredicts on unordered data,
    // and the position of the next write depends on it: the loop takes three
    // times as long as its bytes.
    HPX_CXX_CORE_EXPORT using remove = std::ratio<3>;

    // 4: unique (unique_copy) compares each element with the last one kept
    // and keeps it if they differ. As for remove, the branch on the
    // comparison mispredicts on unordered data and the next write depends on
    // it, and the element kept last is read again for each comparison: the
    // loop takes four times as long as its bytes.
    HPX_CXX_CORE_EXPORT using unique = std::ratio<4>;

    // 6, per output element: merge compares the heads of its two inputs and
    // writes the smaller one. The comparison decides which input is read
    // next, a branch that mispredicts on interleaved inputs, and the next
    // load waits for it, so neither input is streamed: an output element
    // takes six times as long as its bytes. (The vector kernel
    // divides it by the elements of its pack, see merge_elements_per_step_t.)
    HPX_CXX_CORE_EXPORT using merge = std::ratio<6>;

    // 8, per element read: minmax_element compares two elements with each
    // other and then the smaller with the minimum and the larger with the
    // maximum. Three comparisons for two elements, the first a branch that
    // mispredicts on unordered data and decides the other two, each of which
    // may update a running position: an element read takes eight times as
    // long as its bytes.
    HPX_CXX_CORE_EXPORT using minmax_element = std::ratio<8>;

    // 16, per element and pass: a radix pass (IPS^2Ra; a counting sort's
    // count and scatter) reads an element to classify it by its digit, writes
    // it to the buffer of its bucket, and moves the full blocks to their
    // bucket and cleans up the partial ones at the end. An element is read
    // and written several times per pass, and the writes go to as many
    // places as there are buckets: a pass over an element takes sixteen
    // times as long as its bytes.
    HPX_CXX_CORE_EXPORT using radix_sort_pass = std::ratio<16>;

    // 4, per element and step: a step of the sample sort (IPS^4o) with a
    // builtin comparison of builtin keys classifies an element by walking
    // the tree of splitters and writes it to the buffer of its bucket, or
    // partitions a leaf. The element is read and written more than once per
    // step: a step takes four times as long as the element's bytes.
    HPX_CXX_CORE_EXPORT using sort_comparison_step = std::ratio<4>;

    // The datapar kernels that the algorithms' parts take instead of the
    // element-wise loop where the backend has fast pack operations (see
    // datapar_policy_takes_kernel_v): a kernel compares or combines a whole
    // pack of elements at a time and replaces the branch per element with
    // one per pack, so it no longer waits for mispredicted branches. Measured
    // as above, with the algorithm called with a builtin operation on
    // contiguous doubles, so that its parts take the kernel. Only the kernels
    // of the algorithms with a factor above 1 are named; the others take the
    // algorithm's factor (see kernel_iteration_factor).

    // 1: the find kernel compares a pack with the value and tests the mask.
    HPX_CXX_CORE_EXPORT using find_kernel = std::ratio<1>;

    // 1: the minmax_element kernel keeps a pack of minima and one of maxima
    // and reduces them at the end, 7.5 to 10 times faster than the
    // element-wise loop.
    HPX_CXX_CORE_EXPORT using minmax_element_kernel = std::ratio<1>;

    // 1: the unique (unique_copy) kernel compares a pack with the pack one
    // element before it and compresses the kept lanes into the output, 7.5
    // to 10 times faster than the element-wise loop.
    HPX_CXX_CORE_EXPORT using unique_kernel = std::ratio<1>;
}    // namespace hpx::experimental::iteration_factors

namespace hpx::parallel::detail {

    // the algorithms name them without the public namespace
    namespace iteration_factors = hpx::experimental::iteration_factors;
}    // namespace hpx::parallel::detail
