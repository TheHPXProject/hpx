//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/parallel/algorithms/detail/configured_iteration_factors.hpp>
#include <hpx/parallel/util/invoke_projected.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iterator>
#include <string_view>
#include <type_traits>
#endif

// The factors of the iterations of the algorithms: what an iteration takes on
// one core over the run time of the bytes of the elements it reads and writes
// (see task_size_of_iteration and iteration_memory_task_size), for a
// builtin operation or comparison on builtin elements. Each is the time per
// byte of the algorithm's loop over that of copy, measured on one core with
// libs/core/algorithms/tests/performance/task_size_single_loop.cpp
// (--factors; tools/iteration_factors.py combines the outputs of several
// machines) for loops whose elements are in the caches (4 K to 64 K doubles),
// where the overheads of a parallel loop weigh most against its work:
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

    // A factor: a pair of integers, so that times are scaled exactly. They are
    // meant to be small: num * den has to fit into 64 bits.
    HPX_CXX_CORE_EXPORT struct ratio
    {
        std::int64_t num = 1;
        std::int64_t den = 1;

        [[nodiscard]] constexpr float value() const noexcept
        {
            return static_cast<float>(num) / static_cast<float>(den);
        }

        // time times the factor, rounded down to a picosecond
        [[nodiscard]] constexpr hpx::chrono::picoseconds scale(
            hpx::chrono::picoseconds const time) const noexcept
        {
            return time / den * num + time % den * num / den;
        }
    };

    namespace detail {

        // The factor given for the constant of this name when HPX was
        // configured (HPX_WITH_ITERATION_FACTORS_FILE), else the default.
        HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr ratio factor_or(
            std::string_view const name, ratio const default_factor) noexcept
        {
            auto const it = std::ranges::find(
                configured_factors, name, &configured_factor::name);
            return it != configured_factors.end() ? ratio{it->num, it->den} :
                                                    default_factor;
        }
    }    // namespace detail

    // What an iteration of a loop costs (see task_size_of_iteration). For a
    // builtin operation on builtin elements it takes the longer of two times:
    // that of its bytes, times bytes_factor, and that of its operations. An
    // operation takes the time of its task size (see
    // hpx::threads::task_size_duration; nano for a builtin operation) times
    // integer_time for integral elements, times float_time if an element is of
    // a floating-point type: the operations give the time in the caches, the
    // bytes out of them (see task_size_and_time::operations). An operation
    // that gives its own time (hpx::timed_task) takes calls times that time.
    HPX_CXX_CORE_EXPORT struct iteration_cost
    {
        // the time of an iteration over that of its bytes
        ratio bytes_factor{1, 1};

        // the calls of the operation per iteration, 0 if the time doesn't
        // follow from them
        ratio calls{0, 1};

        ratio integer_time{1, 1};
        ratio float_time{1, 1};

        // what each core costs the loop beyond what it costs any loop on the
        // executor (see task_size_and_time::core_cost)
        std::chrono::nanoseconds core_cost{0};

        // The time of an iteration, for loops that don't run on the host,
        // whose memory rates the time of the bytes follows from. If it is
        // set, it is the time whatever is known about the function, the
        // iterators and the bytes. 0: the time follows from those.
        hpx::chrono::picoseconds time{0};
    };

    // The factors below multiply the time of the bytes at HPX's copy rate (see
    // hpx.task_size_chunk_size.copy_bytes_per_ns), which is about that of data
    // that isn't in the caches. Cached data is copied faster, so measured
    // against a copy in the caches a loop's factor is larger than here. These
    // are the factors with which the algorithms ran fastest on several
    // machines, with the data in the caches of the cores that read it and in
    // those of other cores (see task_size_single_loop_test --rates).

    // An iteration that takes the time of its bytes: copy, transform,
    // for_each, fill and the others without a factor of their own.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost memory_bound{};

    // 5/4: count and count_if compare each element with the value (or call
    // the predicate) and add to a counter. The comparison and the add depend
    // on the element, but nothing waits for them except the next add.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost count{
        .bytes_factor = detail::factor_or("count", {5, 4})};

    // 9/2: find compares each element with the value and stops at the first
    // match. The branch is not taken until the match, so it predicts well, but
    // a comparison and a branch per element keep the loop from streaming its
    // elements as copy does: it takes four and a half times as long as its
    // bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost find{
        .bytes_factor = detail::factor_or("find", {9, 2})};

    // 7/2: find_last compares each element with the value as find does, from
    // the last one on: its loop takes three and a half times as long as its
    // bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost find_last{
        .bytes_factor = detail::factor_or("find_last", {7, 2})};

    // 11/2: adjacent_find compares each element with the next one and stops at
    // the first pair that matches. As for find, the branch is not taken until
    // the match and predicts well, and each element is loaded for two
    // comparisons: the loop takes five and a half times as long as its bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost adjacent_find{
        .bytes_factor = detail::factor_or("adjacent_find", {11, 2})};

    // 11/2: is_partitioned calls the predicate for each element and stops at
    // the first element it holds for after one it doesn't hold for. As for
    // find, the branch that ends the loop is not taken until then and predicts
    // well, and each result is compared with the part the loop is in: the
    // loop takes five and a half times as long as its bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost is_partitioned{
        .bytes_factor = detail::factor_or("is_partitioned", {11, 2})};

    // 13/2: is_heap (is_heap_until) compares each element with its parent. The
    // parent is at half the element's position, so the loop reads two
    // streams, one at half the speed of the other, and the comparison of
    // each element waits for the load of its parent: the loop takes six and a
    // half times as long as its bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost is_heap{
        .bytes_factor = detail::factor_or("is_heap", {13, 2})};

    // 2: replace (replace_if, replace_copy, replace_copy_if) compares each
    // element with the old value and writes the new one where it matches. The
    // write does not wait on a branch: the loop takes twice as long as its
    // bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost replace{
        .bytes_factor = detail::factor_or("replace", {2, 1})};

    // 9/2: a reduction step (reduce, or transform_reduce with one range, where
    // the conversion runs while the loop waits) combines each element with the
    // running value. For floating point values each step waits for the one
    // before it through that value, for the latency of the operation: the loop
    // takes four and a half times as long as its bytes. Values of other types
    // have the factor 1: the compiler may combine integers in any order, which
    // it does with vector instructions, so that no step waits for the one
    // before.
    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr iteration_cost reduce = std::is_floating_point_v<T> ?
        iteration_cost{.bytes_factor = detail::factor_or("reduce", {9, 2})} :
        memory_bound;

    // reduce_deterministic adds each element to the three parts of an
    // accumulator, a dozen dependent operations. That takes 0.9 to 3.3 ns on
    // x86-64 and Arm machines, for float and double: two nano calls.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost reduce_deterministic{
        .calls = {1, 1},
        .float_time = {2, 1}};

    // 9/4: transform_reduce with two ranges takes the same steps as reduce, but
    // reads two elements in each.
    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr iteration_cost transform_reduce_binary =
        std::is_floating_point_v<T> ?
        iteration_cost{.bytes_factor = detail::factor_or(
                           "transform_reduce_binary", {9, 4})} :
        memory_bound;

    // 3: copy_if calls the predicate for each element, notes the result, and
    // counts. (Its last step, which copies the elements, isn't part of it.)
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost copy_if{
        .bytes_factor = detail::factor_or("copy_if", {3, 1})};

    // 4: remove (remove_if) compares each element and moves it only if it
    // is kept. The branch on the comparison mispredicts on unordered data,
    // and the position of the next write depends on it: 4 is between the
    // factors for such data (5 to 8) and for data none of which is removed (1
    // to 2). (Other implementations have their own factors.)
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost remove{
        .bytes_factor = detail::factor_or("remove", {4, 1})};

    // 19/2: unique (unique_copy) compares each element with the last one
    // kept and keeps it if they differ. As for remove, the branch on the
    // comparison mispredicts on unordered data and the next write depends on
    // it, and the element kept last is read again for each comparison: the
    // loop takes nine and a half times as long as its bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost unique{
        .bytes_factor = detail::factor_or("unique", {19, 2})};

    // 2: partition_copy writes each element to two buffers without a branch
    // and copies these to the outputs. The factor of the loop alone is 6 (5 for
    // the kernel); its parts first only count the elements the predicate holds
    // for, and with more than 2 they are spread over several cores too early.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost partition_copy{
        .bytes_factor = detail::factor_or("partition_copy", {2, 1})};

    // 2: partition and stable_partition branch on the predicate for each
    // element, which mispredicts on unordered data: the factor of the loops
    // alone is about 15. Their parallel forms end with sequential steps (the
    // blocks left over, the rotations), so with more than 2 they are spread
    // over several cores too early.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost partition{
        .bytes_factor = detail::factor_or("partition", {2, 1})};
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost stable_partition{
        .bytes_factor = detail::factor_or("stable_partition", {2, 1})};

    // 6, per output element: merge compares the heads of its two inputs
    // and writes the smaller one. The comparison decides which input is read
    // next, a branch that mispredicts on interleaved inputs, and the next
    // load waits for it, so neither input is streamed.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost merge{
        .bytes_factor = detail::factor_or("merge", {6, 1})};

    // 9, per element of the inputs: the set operations compare the heads of
    // their two inputs as merge does, mostly twice, to find out whether they
    // are equal. The comparisons decide which input is read next and which
    // elements are kept, branches that mispredict on interleaved inputs.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost set_operation{
        .bytes_factor = detail::factor_or("set_operation", {9, 1})};

    // 6, per element of the first range: includes compares it with the next
    // element of the second one, mostly twice, to find out whether they are
    // equal.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost includes{
        .bytes_factor = detail::factor_or("includes", {6, 1})};

    // 12, per node: make_heap compares the children of a node with each other
    // and the larger one with the node, and moves it up if it is larger. Both
    // branches mispredict on unordered data, and the loop goes on with the
    // child it has moved.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost make_heap{
        .bytes_factor = detail::factor_or("make_heap", {12, 1})};

    // 6, per element read: minmax_element compares two elements with each
    // other and then the smaller with the minimum and the larger with the
    // maximum. Three comparisons for two elements, the first a branch that
    // mispredicts on unordered data and decides the other two, each of which
    // may update a running position.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost minmax_element{
        .bytes_factor = detail::factor_or("minmax_element", {6, 1})};

    // 16, per element and pass: a radix pass (IPS^2Ra; a counting sort's
    // count and scatter) reads an element to classify it by its digit, writes
    // it to the buffer of its bucket, and moves the full blocks to their
    // bucket and cleans up the partial ones at the end. An element is read
    // and written several times per pass, and the writes go to as many
    // places as there are buckets: a pass over an element takes sixteen
    // times as long as its bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost radix_sort_pass{
        .bytes_factor = detail::factor_or("radix_sort_pass", {16, 1})};

    // 4, per element and step: a step of the sample sort (IPS^4o) with a
    // builtin comparison of builtin keys classifies an element by walking
    // the tree of splitters and writes it to the buffer of its bucket, or
    // partitions a leaf. The element is read and written more than once per
    // step: a step takes four times as long as the element's bytes.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost sort_comparison_step{
        .bytes_factor = detail::factor_or("sort_comparison_step", {4, 1})};

    // A loop that the compiler doesn't vectorize, each element combined with
    // the result for the one before it (the scans' sequential loop): one
    // call per element, and each call waits for the one before it, for the
    // latency of the operation. Measured on one core (inclusive_scan with
    // std::plus on 1- to 8-byte integers, float and double): an integer add
    // takes 0.37 to 0.51 ns on four x86-64 machines and an Arm one (0.71 ns
    // for 1- and 2-byte integers on the latter, which extends each sum to
    // its width), a floating-point add 0.72 to 1.30 ns, whatever the size
    // of the element: half a nano call and one nano call.
    //
    // On several cores a scan goes over the elements a second time, and the
    // results of its chunks are combined in order: each core costs it more
    // than any other loop. Fitted to the best core counts of inclusive_scan and
    // exclusive_scan (1- to 8-byte integers, float and double, 4 K to 1 M
    // elements, data in the cores' caches, in other cores' and in memory) on
    // 11 pools of 5 machines: the same value suits the shared suspending
    // fork-join and the parallel executor, 500 to 900 ns do as well.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost scan_chain{
        .calls = {1, 1},
        .integer_time = {1, 2},
        .float_time = {1, 1},
        .core_cost = std::chrono::nanoseconds(700)};

    // A scan by key compares each key with the one before it as well, and
    // selects between the sum and the start of a new group. Measured on one
    // core (1- to 8-byte integers, float and double): mostly 0.6 to 1.3 ns on
    // two x86-64 machines and an Arm one, and up to 3 ns where the ends of the
    // groups mispredict: one nano call. Its parallel form takes the steps of a
    // scan.
    HPX_CXX_CORE_EXPORT inline constexpr iteration_cost scan_by_key_chain{
        .calls = {1, 1},
        .core_cost = scan_chain.core_cost};
}    // namespace hpx::experimental::iteration_factors

namespace hpx::parallel::detail {

    // the algorithms name them without the public namespace
    namespace iteration_factors = hpx::experimental::iteration_factors;

    // What an iteration of the loop costs that the parts of a parallel
    // algorithm run: Tag is the dispatch point the algorithm calls for its
    // parts, for the kind of the policy (sequential_find_t<policy_kind_t<
    // ExPolicy>>, for instance), Args the types the choice of the loop depends
    // on: the iterators, the function (or the type of the value) and the
    // projections, decayed. The kind is the one the dispatch point is called
    // with: policy_kind_no_unseq_t for those that run no unsequenced loops (the
    // first step of the scans, unique). Tag has the kind also where the
    // algorithm calls the dispatch point with the policy itself (find_if, for
    // instance): the kind has all of the policy that the choice of the loop
    // depends on. for_each and transform name one dispatch point for the loops
    // with and without projections (loop_n_t, transform_loop_n_t,
    // transform_binary_loop_n_t), Args tell the two apart.
    //
    // The primary template is for the loops that take the time of their bytes.
    // Each other dispatch point has a specialization for all kinds and Args
    // with the cost of its own loop.
    //
    // Another implementation of the dispatch point, taken for some of these
    // types, specializes this for them with its own cost, next to its overload
    // of the dispatch point and under the same condition, so that the cost
    // describes the loop that runs. A backend names its kind of policy in Tag
    // (policy_kind with its Backend) and the Args
    // one by one: such a specialization is preferred over ours. One that only
    // has a condition on the kind is ambiguous with one of our kernels'
    // wherever both apply.
    HPX_CXX_CORE_EXPORT template <typename Tag, typename... Args>
    struct parts_iteration_cost
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::memory_bound;
    };

    // The algorithms ask with this. It decays the Args, they can be given as
    // they were deduced.
    HPX_CXX_CORE_EXPORT template <typename Tag, typename... Args>
    inline constexpr iteration_factors::iteration_cost parts_iteration_cost_v =
        parts_iteration_cost<Tag, std::decay_t<Args>...>::value;

    // Whether the loop that Tag runs for Args (see parts_iteration_cost) calls
    // the functions it was given with several elements at once, whatever the
    // policy says. The implementations of a dispatch point that do so specialize
    // this next to their overload, under the same condition.
    HPX_CXX_CORE_EXPORT template <typename Tag, typename... Args>
    struct parts_call_with_packs : std::false_type
    {
    };

    // The type of the elements an argument of an algorithm refers to: what an
    // iterator (the first one of a zip_iterator) points to, or the type itself.
    // The latter is no element for the packs if it is a class, a function object
    // for instance.
    HPX_CXX_CORE_EXPORT template <typename T>
    struct argument_element
    {
        using type = std::conditional_t<std::is_class_v<T>, void, T>;
    };

    template <typename T, typename... Ts>
    struct argument_element<hpx::tuple<T, Ts...>>
    {
        using type = std::remove_cvref_t<T>;
    };

    template <typename Iter>
        requires requires { typename std::iter_value_t<Iter>; }
    struct argument_element<Iter> : argument_element<std::iter_value_t<Iter>>
    {
    };

    // The function object an argument of an algorithm calls.
    HPX_CXX_CORE_EXPORT template <typename F>
    struct argument_function
    {
        using type = F;
    };

    template <typename F>
    struct argument_function<std::reference_wrapper<F>> : argument_function<F>
    {
    };

    template <typename Pred, typename Proj>
    struct argument_function<util::invoke_projected<Pred, Proj>>
      : argument_function<std::decay_t<Pred>>
    {
    };

    // Whether F may be called with packs of T (see hpx::simd_safe) and isn't an
    // operation HPX knows: it applies those itself, they don't throw.
    HPX_CXX_CORE_EXPORT template <typename F, typename T>
    inline constexpr bool is_marked_function_v =
        hpx::traits::is_simd_safe_v<F, T> &&
        hpx::traits::binary_operation_of_v<F, T> ==
            hpx::traits::binary_operation::none &&
        hpx::traits::unary_operation_of_v<F, T> ==
            hpx::traits::unary_operation::none &&
        hpx::traits::comparison_of_v<F, T> ==
            hpx::traits::comparison_kind::none &&
        !hpx::traits::is_identity_projection_v<F>;

    template <typename F>
    inline constexpr bool is_marked_function_v<F, void> = false;

    // Whether one of the Args is such a function for the elements of any of
    // them.
    HPX_CXX_CORE_EXPORT template <typename F, typename... Args>
    inline constexpr bool is_marked_function_for_v =
        (is_marked_function_v<typename argument_function<F>::type,
             typename argument_element<Args>::type> ||
            ...);

    HPX_CXX_CORE_EXPORT template <typename... Args>
    struct has_marked_function
      : std::bool_constant<(is_marked_function_for_v<Args, Args...> || ...)>
    {
    };

    // The algorithms ask with this: whether the parts call a function of the
    // user with several elements at once. An exception thrown by such a call
    // doesn't tell which of the elements caused it, it terminates the program as
    // it does for the unsequenced policies. If all functions are operations HPX
    // knows only something else can throw, the executor for instance: that is
    // reported as always.
    HPX_CXX_CORE_EXPORT template <typename Tag, typename... Args>
    inline constexpr bool parts_call_with_packs_v =
        std::conjunction_v<parts_call_with_packs<Tag, std::decay_t<Args>...>,
            has_marked_function<std::decay_t<Args>...>>;
}    // namespace hpx::parallel::detail
