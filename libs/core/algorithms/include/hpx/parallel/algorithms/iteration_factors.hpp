//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <ratio>
#include <type_traits>
#endif

// The factors of the iterations of the algorithms: what an iteration takes on
// one core over the run time of the bytes of the elements it reads and writes
// (see task_size_of_iteration_with and iteration_memory_task_size), for a
// builtin operation or comparison on builtin elements. Each is the time per
// byte of the algorithm's loop over that of copy, measured on one core with
// libs/core/algorithms/tests/performance/task_size_single_loop.cpp
// (--per_element) for loops whose elements are in the caches (4 K to 64 K
// doubles), where the overheads of a parallel loop weigh most against its work:
// each loop on par's executor through the path of a loop on one core, with
// other values for each timed run so that the branch predictor doesn't learn
// their outcomes. The geometric mean over three x86-64 and two Arm core types,
// rounded to a half below 10; one within about 25 percent of 1 is 1 (a smaller
// factor gained nothing measurable). Loops over elements in memory take less
// over copy, as both wait for the same bytes. The sorts' factors are measured
// with benchmark_sort.cpp for uniformly distributed keys. A factor above 1
// comes from work for an element that depends on the result of the operation: a
// branch on the element's value, which mispredicts on unordered data, and the
// loads or stores that wait for it. The algorithms use them from here, and so
// do the tuning tools, which time loops by the work HPX estimates for them.
namespace hpx::experimental::iteration_factors {

    // An iteration that takes the time of its bytes: copy, transform,
    // for_each, fill and the others without a factor of their own.
    HPX_CXX_CORE_EXPORT using memory_bound = std::ratio<1>;

    // 5/2: count and count_if compare each element with the value (or call
    // the predicate) and add to a counter. The comparison and the add depend
    // on the element, but nothing waits for them except the next add: the
    // loop takes two and a half times as long as its bytes.
    HPX_CXX_CORE_EXPORT using count = std::ratio<5, 2>;

    // 9/2: find compares each element with the value and stops at the first
    // match. The branch is not taken until the match, so it predicts well, but
    // a comparison and a branch per element keep the loop from streaming its
    // elements as copy does: it takes four and a half times as long as its
    // bytes.
    HPX_CXX_CORE_EXPORT using find = std::ratio<9, 2>;

    // 7/2: find_last compares each element with the value as find does, from
    // the last one on: its loop takes three and a half times as long as its
    // bytes.
    HPX_CXX_CORE_EXPORT using find_last = std::ratio<7, 2>;

    // 11/2: adjacent_find compares each element with the next one and stops at
    // the first pair that matches. As for find, the branch is not taken until
    // the match and predicts well, and each element is loaded for two
    // comparisons: the loop takes five and a half times as long as its bytes.
    HPX_CXX_CORE_EXPORT using adjacent_find = std::ratio<11, 2>;

    // 11/2: is_partitioned calls the predicate for each element and stops at
    // the first element it holds for after one it doesn't hold for. As for
    // find, the branch that ends the loop is not taken until then and predicts
    // well, and each result is compared with the part the loop is in: the
    // loop takes five and a half times as long as its bytes.
    HPX_CXX_CORE_EXPORT using is_partitioned = std::ratio<11, 2>;

    // 13/2: is_heap (is_heap_until) compares each element with its parent. The
    // parent is at half the element's position, so the loop reads two
    // streams, one at half the speed of the other, and the comparison of
    // each element waits for the load of its parent: the loop takes six and a
    // half times as long as its bytes.
    HPX_CXX_CORE_EXPORT using is_heap = std::ratio<13, 2>;

    // 2: replace (replace_if, replace_copy, replace_copy_if) compares each
    // element with the old value and writes the new one where it matches. The
    // write does not wait on a branch: the loop takes twice as long as its
    // bytes.
    HPX_CXX_CORE_EXPORT using replace = std::ratio<2>;

    // 9: a reduction step (reduce, or transform_reduce with one range, where
    // the conversion runs while the loop waits) combines each element with the
    // running value. For floating point values each step waits for the one
    // before it through that value, for the latency of the operation: the loop
    // takes nine times as long as its bytes. Values of other types have the
    // factor 1: the compiler may combine integers in any order, which it does
    // with vector instructions, so that no step waits for the one before.
    HPX_CXX_CORE_EXPORT template <typename T>
    using reduce = std::conditional_t<std::is_floating_point_v<T>,
        std::ratio<9>, memory_bound>;

    // 9/2: transform_reduce with two ranges takes the same steps as reduce, but
    // reads two elements in each.
    HPX_CXX_CORE_EXPORT template <typename T>
    using transform_reduce_binary =
        std::conditional_t<std::is_floating_point_v<T>, std::ratio<9, 2>,
            memory_bound>;

    // 11: remove (remove_if) compares each element and moves it only if it
    // is kept. The branch on the comparison mispredicts on unordered data,
    // and the position of the next write depends on it: the loop takes eleven
    // times as long as its bytes. (It takes about three times as long if
    // nothing is removed. The datapar kernel has its own factor.)
    HPX_CXX_CORE_EXPORT using remove = std::ratio<11>;

    // 19/2: unique (unique_copy) compares each element with the last one
    // kept and keeps it if they differ. As for remove, the branch on the
    // comparison mispredicts on unordered data and the next write depends on
    // it, and the element kept last is read again for each comparison: the
    // loop takes nine and a half times as long as its bytes.
    HPX_CXX_CORE_EXPORT using unique = std::ratio<19, 2>;

    // 2: partition_copy writes each element to two buffers without a branch
    // and copies these to the outputs. The factor of the loop alone is 6 (5 for
    // the kernel); its parts first only count the elements the predicate holds
    // for, and with more than 2 they are spread over several cores too early.
    HPX_CXX_CORE_EXPORT using partition_copy = std::ratio<2>;

    // 21, per output element: merge compares the heads of its two inputs
    // and writes the smaller one. The comparison decides which input is read
    // next, a branch that mispredicts on interleaved inputs, and the next
    // load waits for it, so neither input is streamed: an output element
    // takes twenty-one times as long as its bytes.
    HPX_CXX_CORE_EXPORT using merge = std::ratio<21>;

    // 22, per element read: minmax_element compares two elements with each
    // other and then the smaller with the minimum and the larger with the
    // maximum. Three comparisons for two elements, the first a branch that
    // mispredicts on unordered data and decides the other two, each of which
    // may update a running position: an element read takes twenty-two times
    // as long as its bytes.
    HPX_CXX_CORE_EXPORT using minmax_element = std::ratio<22>;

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

    // The operations of an iteration whose time follows from them rather
    // than from its bytes: Calls calls of the operation per iteration (a
    // std::ratio), each taking the time of the operation's task size (see
    // hpx::threads::task_size_duration; nano for a builtin operation on
    // builtin elements) times IntegerTime for integral elements, times
    // FloatTime if an element is of a floating-point type (std::ratios). The
    // bytes of the iteration times BytesFactor (a std::ratio, as the factors
    // above) are the floor: the iteration takes the longer of the two, the
    // operations in the caches, the bytes out of them (see
    // task_size_and_time::operations). An operation that gives its own time
    // (hpx::timed_task) takes Calls times that time.
    HPX_CXX_CORE_EXPORT template <typename Calls, typename IntegerTime,
        typename FloatTime, typename BytesFactor = std::ratio<1>>
    struct operations
    {
        using calls = Calls;
        using integer_time = IntegerTime;
        using float_time = FloatTime;
        using bytes_factor = BytesFactor;

        // the time of a call on elements of the types Values: FloatTime if
        // one of them is of a floating-point type, else IntegerTime
        template <typename... Values>
        using call_time =
            std::conditional_t<(std::is_floating_point_v<Values> || ...),
                FloatTime, IntegerTime>;

        // the time of the operations of an iteration on elements of the
        // types Values: Calls calls of call_time each
        template <typename... Values>
        using iteration_time = std::ratio_multiply<Calls, call_time<Values...>>;
    };

    // The factor of the bytes of an iteration: a std::ratio factor itself,
    // the BytesFactor of an operation count.
    HPX_CXX_CORE_EXPORT template <typename Factor>
    struct bytes_factor_of
    {
        using type = Factor;
    };

    template <typename Calls, typename IntegerTime, typename FloatTime,
        typename BytesFactor>
    struct bytes_factor_of<
        operations<Calls, IntegerTime, FloatTime, BytesFactor>>
    {
        using type = BytesFactor;
    };

    HPX_CXX_CORE_EXPORT template <typename Factor>
    using bytes_factor_t = typename bytes_factor_of<Factor>::type;

    // Whether a factor is an operation count (operations) rather than a
    // std::ratio.
    HPX_CXX_CORE_EXPORT template <typename Factor>
    inline constexpr bool is_operation_count_v = false;

    template <typename Calls, typename IntegerTime, typename FloatTime,
        typename BytesFactor>
    inline constexpr bool is_operation_count_v<
        operations<Calls, IntegerTime, FloatTime, BytesFactor>> = true;

    // A loop that the compiler doesn't vectorize, each element combined with
    // the result for the one before it (the scans' sequential loop): one
    // call per element, and each call waits for the one before it, for the
    // latency of the operation. Measured on one core (inclusive_scan with
    // std::plus on 1- to 8-byte integers, float and double): an integer add
    // takes 0.37 to 0.51 ns on four x86-64 machines and an Arm one (0.71 ns
    // for 1- and 2-byte integers on the latter, which extends each sum to
    // its width), a floating-point add 0.72 to 1.30 ns, whatever the size
    // of the element: half a nano call and one nano call.
    HPX_CXX_CORE_EXPORT using scan_chain =
        operations<std::ratio<1>, std::ratio<1, 2>, std::ratio<1>>;

    // What each core costs a scan beyond what it costs any loop on the
    // executor (see task_size_and_time::core_cost): on several cores a scan
    // goes over the elements a second time, and the results of its chunks are
    // combined in order. Fitted to the best core counts of inclusive_scan and
    // exclusive_scan (1- to 8-byte integers, float and double, 4 K to 1 M
    // elements, data in the cores' caches, in other cores' and in memory) on
    // 11 pools of 5 machines: the same value suits the shared suspending
    // fork-join and the parallel executor, 500 to 900 ns do as well.
    HPX_CXX_CORE_EXPORT inline constexpr std::chrono::nanoseconds
        scan_core_cost(700);
}    // namespace hpx::experimental::iteration_factors

namespace hpx::parallel::detail {

    // the algorithms name them without the public namespace
    namespace iteration_factors = hpx::experimental::iteration_factors;
}    // namespace hpx::parallel::detail
