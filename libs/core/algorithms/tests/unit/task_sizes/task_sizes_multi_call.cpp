//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <type_traits>
#include <vector>

#include "task_size_checks.hpp"

using hpx::threads::task_size;
using task_size_checks::check_only_size;

using par_policy = hpx::execution::parallel_policy;

// The worker tasks of the algorithms that compare an element with more than
// one other element. The only worker runs all chunks in one task: a chunk of
// 100 iterations of a nano comparison is small and 100 small chunks make a
// medium task.
//
// A builtin comparison on builtin elements (the default ones, std::less<> and
// the like) has the run time of the bytes the iteration reads instead (see
// hpx::traits::is_memory_bound_builtin_operation): an int is 4 bytes, 0.125 ns
// at the default 16 bytes per nanosecond (two ints 0.25 ns): a chunk of 100
// iterations is nano and the worker's call of 100 chunks small.
// minmax_element's element-wise loop has 6 times the run time of the int it
// reads (see hpx::experimental::iteration_factors::minmax_element), 0.75 ns: a
// chunk of 200 iterations is small and the worker's call of 100 chunks
// medium.
#if defined(HPX_HAVE_DATAPAR)
// Where the parts run the datapar kernel instead (contiguous builtin elements,
// see the specialization of hpx::parallel::detail::parts_iteration_cost in
// hpx/parallel/datapar/minmax.hpp), an iteration has the run time of its int,
// as for min_element.
#endif
//
// The sizes are counted when the scheduler creates a thread (see
// task_size_checks.hpp). The task policy makes the algorithms asynchronous,
// they return a future: with a synchronous policy, the executor would run the
// queue of the calling thread inline instead of creating a thread for it, and
// with a single worker that is the only queue, so no thread would be counted.
// Whether two costs are the same: that of a kernel or that of the
// algorithm's own loop.
constexpr bool same_factor(
    hpx::experimental::iteration_factors::iteration_cost const& lhs,
    hpx::experimental::iteration_factors::iteration_cost const& rhs)
{
    return lhs.bytes_factor.num == rhs.bytes_factor.num &&
        lhs.bytes_factor.den == rhs.bytes_factor.den;
}

void test_multi_call_sizes()
{
    auto const by_100 =
        hpx::execution::par(hpx::execution::task)
            .with(hpx::execution::experimental::static_chunk_size(100));

    std::vector<int> v(10000, 1);
    std::vector<int> const needle(3, 2);

    // min_element, max_element, minmax_element compare two elements
    check_only_size([&] { hpx::min_element(by_100, v.begin(), v.end()).get(); },
        task_size::small_);
    check_only_size([&] { hpx::max_element(by_100, v.begin(), v.end()).get(); },
        task_size::small_);

    // minmax_element runs its element-wise loop on a deque
    auto const by_200 =
        hpx::execution::par(hpx::execution::task)
            .with(hpx::execution::experimental::static_chunk_size(200));
    std::vector<int> const w(20000, 1);
    std::deque<int> const d(20000, 1);
    check_only_size(
        [&] { hpx::minmax_element(by_200, d.begin(), d.end()).get(); },
        task_size::medium);

#if defined(HPX_HAVE_DATAPAR)
    // on a vector the parts take the kernel where it applies (contiguous
    // builtin elements), else the element-wise loop
    namespace detail = hpx::parallel::detail;
    constexpr bool minmax_kernel =
        !same_factor(hpx::experimental::iteration_factors::minmax_element,
            detail::parts_iteration_cost_v<
                detail::sequential_minmax_element_t<
                    detail::policy_kind_t<std::decay_t<decltype(by_200)>>>,
                std::vector<int>::const_iterator, detail::less, hpx::identity>);
    check_only_size(
        [&] { hpx::minmax_element(by_200, w.begin(), w.end()).get(); },
        minmax_kernel ? task_size::small_ : task_size::medium);
#else
    check_only_size(
        [&] { hpx::minmax_element(by_200, w.begin(), w.end()).get(); },
        task_size::medium);
#endif

    // lexicographical_compare compares two elements in both orders
    check_only_size(
        [&] {
            hpx::lexicographical_compare(
                by_100, v.begin(), v.end(), v.begin(), v.end())
                .get();
        },
        task_size::small_);

    // find_end and search: most positions don't match the first element of
    // the sequence
    check_only_size(
        [&] {
            hpx::find_end(
                by_100, v.begin(), v.end(), needle.begin(), needle.end())
                .get();
        },
        task_size::small_);
    check_only_size(
        [&] {
            hpx::search(
                by_100, v.begin(), v.end(), needle.begin(), needle.end())
                .get();
        },
        task_size::small_);

    // find_first_of compares an element with each element of the second
    // range, search_n with count elements: with 100 of them an iteration is
    // small, which makes the task large
    std::vector<int> const one(1, 2);
    std::vector<int> const hundred(100, 2);
    check_only_size(
        [&] {
            hpx::find_first_of(
                by_100, v.begin(), v.end(), one.begin(), one.end())
                .get();
        },
        task_size::medium);
    check_only_size(
        [&] {
            hpx::find_first_of(
                by_100, v.begin(), v.end(), hundred.begin(), hundred.end())
                .get();
        },
        task_size::large);
    check_only_size(
        [&] { hpx::search_n(by_100, v.begin(), v.end(), 1, 2).get(); },
        task_size::medium);
    check_only_size(
        [&] { hpx::search_n(by_100, v.begin(), v.end(), 100, 2).get(); },
        task_size::large);

    // a comparison that gives its own time: 100 of 0.2 ns each make 20 ns
    auto const timed_equal = hpx::timed_task(
        [](int a, int b) { return a == b; }, hpx::chrono::picoseconds(200));
    check_only_size(
        [&] {
            hpx::find_first_of(by_100, v.begin(), v.end(), hundred.begin(),
                hundred.end(), timed_equal)
                .get();
        },
        task_size::medium);
    check_only_size(
        [&] {
            hpx::search_n(by_100, v.begin(), v.end(), 100, 2, timed_equal)
                .get();
        },
        task_size::medium);

    // a size given to the comparison wins, one without a size has none
    auto const less = [](int a, int b) { return a < b; };
    check_only_size(
        [&] {
            hpx::min_element(by_100, v.begin(), v.end(), hpx::nano_task(less))
                .get();
        },
        task_size::medium);
    check_only_size(
        [&] { hpx::min_element(by_100, v.begin(), v.end(), less).get(); },
        task_size::unknown);

    // a projection hides the type the comparison is called with
    auto const identity = [](int i) { return i; };
    check_only_size(
        [&] {
            hpx::ranges::min_element(by_100, v, std::less<>(), identity).get();
        },
        task_size::unknown);

    // comparisons of other types have no size
    std::vector<std::string> s(10000, "1");
    check_only_size([&] { hpx::min_element(by_100, s.begin(), s.end()).get(); },
        task_size::unknown);
}

// a dispatch point whose parts run a loop with a cost of its own
struct test_parts
{
};

template <>
struct hpx::parallel::detail::parts_iteration_cost<test_parts>
{
    static constexpr hpx::experimental::iteration_factors::iteration_cost value{
        .bytes_factor = {1, 2}};
};

// a dispatch point with a cost of its own for these types only
struct test_parts_of
{
};

template <>
struct hpx::parallel::detail::parts_iteration_cost<test_parts_of, int*,
    test_parts>
{
    static constexpr hpx::experimental::iteration_factors::iteration_cost value{
        .bytes_factor = {1, 3}};
};

// An iteration takes the time of its bytes times the factor of the cost of the
// loop its dispatch point runs, which is 1 for a dispatch point without a cost
// of its own.
void test_parts_iteration_cost()
{
    namespace detail = hpx::parallel::detail;
    using argument = detail::task_size_argument_t<double*, hpx::identity>;

    double const element = 0.0;
    auto const with_cost =
        detail::task_size_of_iteration<par_policy, argument, argument>(
            detail::parts_iteration_cost_v<test_parts>, std::less<>(),
            &element);
    HPX_TEST_EQ(with_cost.factor, 0.5f);

    auto const without_cost =
        detail::task_size_of_iteration<par_policy, argument, argument>(
            detail::parts_iteration_cost_v<int>, std::less<>(), &element);
    HPX_TEST_EQ(without_cost.factor, 1.0f);

    static_assert(same_factor(
        detail::parts_iteration_cost_v<
            detail::sequential_count_t<detail::policy_kind_t<par_policy>>, int*,
            detail::equal_to, hpx::identity>,
        hpx::experimental::iteration_factors::count));

    // the types can be given as they were deduced, with const and references
    static_assert(same_factor(
        detail::parts_iteration_cost_v<test_parts_of, int* const&, test_parts&>,
        detail::parts_iteration_cost<test_parts_of, int*, test_parts>::value));
    static_assert(
        !same_factor(detail::parts_iteration_cost_v<test_parts_of, int*, int>,
            detail::parts_iteration_cost_v<test_parts_of, int*, test_parts>));
}

// The calls of an iteration (iteration_cost::calls) give the time of the
// operations next to the bytes: the scans' chain is half a nano call per
// integer element and a nano call per floating-point element, and an
// operation that gives its own time is called the counted number of times.
// task_size_chunk_size takes the longer of the bytes' time and the
// operations' time.
void test_operation_counts()
{
    namespace detail = hpx::parallel::detail;
    namespace factors = hpx::experimental::iteration_factors;
    using namespace std::chrono_literals;

    static_assert(factors::scan_chain.calls.num == 1);
    static_assert(factors::reduce<int>.calls.num == 0);

    using int_argument =
        detail::task_size_argument_t<int const*, hpx::identity>;

    int const i = 0;
    auto const ints =
        detail::task_size_of_iteration<par_policy, int const&, int_argument>(
            factors::scan_chain, std::plus<>(), &i, detail::writes(&i));
    HPX_TEST_EQ(ints.bytes, std::size_t(8));
    HPX_TEST_EQ(ints.factor, 1.0f);
    HPX_TEST_EQ(ints.operations.count(), std::int64_t(500));
    HPX_TEST(ints.core_cost == factors::scan_chain.core_cost);

    double const d = 0.0;
    auto const doubles =
        detail::task_size_of_iteration<par_policy, double const&,
            detail::task_size_argument_t<double const*, hpx::identity>>(
            factors::scan_chain, std::plus<>(), &d, detail::writes(&d));
    HPX_TEST_EQ(doubles.bytes, std::size_t(16));
    HPX_TEST_EQ(doubles.operations.count(), std::int64_t(1000));

    // the operations reach task_size_chunk_size through the loop body
    hpx::execution::experimental::task_size_chunk_size const chunk_size;
    auto const body = hpx::threads::detail::with_task_size([](int) {}, ints);
    auto const iteration = chunk_size.measure_iteration(
        hpx::execution::par.executor(), body, 1000);
    HPX_TEST(iteration.as_picoseconds() >= hpx::chrono::picoseconds(500));

    // a cost without calls gives no operations
    auto const counted =
        detail::task_size_of_iteration<par_policy, int const&, int_argument>(
            factors::count, std::plus<>(), &i, detail::writes(&i));
    HPX_TEST_EQ(counted.operations.count(), std::int64_t(0));
    HPX_TEST_EQ(counted.core_cost.count(), std::int64_t(0));

    // an operation of 10 ns called twice per iteration
    constexpr factors::iteration_cost twice{.calls = {2, 1}};
    auto const timed = hpx::timed_task([](int, int) { return 0; }, 10ns);
    auto const timed_twice =
        detail::task_size_of_iteration<par_policy, int const&, int_argument>(
            twice, timed, &i, detail::writes(&i));
    HPX_TEST_EQ(timed_twice.time.count(), std::int64_t(20000));
    HPX_TEST(timed_twice.size == task_size::nano);

    // without calls the annotated time is the iteration's
    auto const timed_once =
        detail::task_size_of_iteration<par_policy, int const&, int_argument>(
            factors::count, timed, &i, detail::writes(&i));
    HPX_TEST_EQ(timed_once.time.count(), std::int64_t(10000));
}

// What an iteration does with the elements of its iterators: the bytes it moves
// count each element read and each written, the footprint an element that is
// read and written back only once.
void test_accesses()
{
    namespace detail = hpx::parallel::detail;
    namespace factors = hpx::experimental::iteration_factors;

    auto const size = [](auto const&... accesses) {
        return detail::task_size_of_iteration<par_policy, int const&,
            int const&>(factors::memory_bound, std::plus<>(), accesses...);
    };

    int elements[2] = {0, 0};
    int* const first = &elements[0];
    int* const second = &elements[1];

    auto const read = size(first);
    HPX_TEST_EQ(read.bytes, std::size_t(4));
    HPX_TEST_EQ(read.footprint, std::size_t(0));

    // a plain iterator isn't compared with the one written
    auto const not_compared = size(first, detail::writes(first));
    HPX_TEST_EQ(not_compared.bytes, std::size_t(8));
    HPX_TEST_EQ(not_compared.footprint, std::size_t(0));

    auto const copied =
        size(detail::reads(first, true), detail::writes(second));
    HPX_TEST_EQ(copied.bytes, std::size_t(8));
    HPX_TEST_EQ(copied.footprint, std::size_t(0));

    auto const in_place =
        size(detail::reads(first, true), detail::writes(first));
    HPX_TEST_EQ(in_place.bytes, std::size_t(8));
    HPX_TEST_EQ(in_place.footprint, std::size_t(4));

    // the iterators of an empty range aren't dereferenced
    auto const empty = size(detail::reads(first, false), detail::writes(first));
    HPX_TEST_EQ(empty.footprint, std::size_t(0));

    // each of two inputs may be the output
    auto const over_first = size(detail::reads(first, true),
        detail::reads(second, true), detail::writes(first));
    HPX_TEST_EQ(over_first.bytes, std::size_t(12));
    HPX_TEST_EQ(over_first.footprint, std::size_t(8));
    auto const over_second = size(detail::reads(first, true),
        detail::reads(second, true), detail::writes(second));
    HPX_TEST_EQ(over_second.footprint, std::size_t(8));

    // or all three may be the same
    auto const over_both = size(detail::reads(first, true),
        detail::reads(first, true), detail::writes(first));
    HPX_TEST_EQ(over_both.bytes, std::size_t(12));
    HPX_TEST_EQ(over_both.footprint, std::size_t(4));

    // an element that is only read twice isn't changed in place
    auto const read_twice = size(detail::reads(first, true),
        detail::reads(first, true), detail::writes(second));
    HPX_TEST_EQ(read_twice.bytes, std::size_t(12));
    HPX_TEST_EQ(read_twice.footprint, std::size_t(0));

    auto const updated = size(detail::updates(first));
    HPX_TEST_EQ(updated.bytes, std::size_t(8));
    HPX_TEST_EQ(updated.footprint, std::size_t(4));

    // only an element that is read counts as dereferenced, for a computed one
    // that takes any time
    auto const computed = hpx::util::transform_iterator(
        first, [](int const* it) { return *it + 1; });
    HPX_TEST(size(computed, detail::writes(first)).size == task_size::unknown);
    HPX_TEST(size(first, detail::writes(computed)).size == read.size);
}

// A cost that gives the time of an iteration: it is taken whatever is known
// about the function and the iterators.
void test_cost_with_time()
{
    namespace detail = hpx::parallel::detail;
    namespace factors = hpx::experimental::iteration_factors;
    using namespace std::chrono_literals;

    constexpr factors::iteration_cost cost{.bytes_factor = {9, 1},
        .core_cost = 300ns,
        .time = hpx::chrono::picoseconds(120000)};
    using argument = detail::task_size_argument_t<int const*, hpx::identity>;

    auto const test_time = [](hpx::threads::task_size_and_time const& size) {
        HPX_TEST_EQ(size.time.count(), std::int64_t(120000));
        HPX_TEST(size.size == task_size::small_);
        HPX_TEST_EQ(size.bytes, std::size_t(0));
        HPX_TEST(size.core_cost == 300ns);
    };

    int const i = 0;
    auto const unknown = [](int, int) { return true; };
    test_time(detail::task_size_of_iteration<par_policy, argument, argument>(
        cost, std::less<>(), &i));
    test_time(detail::task_size_of_iteration<par_policy, argument, argument>(
        cost, unknown, &i));
    test_time(detail::task_size_of_iteration<par_policy, argument, argument>(
        cost, hpx::timed_task(unknown, 10ns), &i));
    test_time(detail::task_size_of_call<par_policy, argument, argument>(
        cost, unknown));

    // an iterator that computes its element makes the size of an iteration
    // unknown otherwise
    auto const computed = hpx::util::transform_iterator(
        &i, [](int const* it) { return *it + 1; });
    test_time(detail::task_size_of_iteration<par_policy, int, int>(
        cost, std::less<>(), computed));
    HPX_TEST((detail::task_size_of_iteration<par_policy, int, int>(
                  factors::count, std::less<>(), computed)
                  .size == task_size::unknown));
}

#if defined(HPX_HAVE_DATAPAR)
// The costs adjacent_find and is_heap give their parts: the kernel's where
// the kernel applies (contiguous builtin elements and the default
// comparison), else that of the algorithm's own loop (a lambda, which no
// kernel knows).
void test_kernel_costs()
{
    namespace detail = hpx::parallel::detail;
    namespace factors = hpx::experimental::iteration_factors;
    using kind =
        detail::policy_kind_t<std::decay_t<decltype(hpx::execution::par)>>;
    using iterator = std::vector<double>::iterator;
    using zip_iterator = hpx::util::zip_iterator<iterator, iterator>;
    auto const lambda = [](double x, double y) { return x == y; };
    using lambda_type = decltype(lambda);

    constexpr auto adjacent_find_cost = detail::parts_iteration_cost_v<
        detail::sequential_adjacent_find_t<kind>, zip_iterator,
        hpx::parallel::util::invoke_projected<detail::equal_to, hpx::identity>>;
    constexpr auto adjacent_find_lambda_cost =
        detail::parts_iteration_cost_v<detail::sequential_adjacent_find_t<kind>,
            zip_iterator,
            hpx::parallel::util::invoke_projected<lambda_type, hpx::identity>>;
    constexpr auto is_heap_cost =
        detail::parts_iteration_cost_v<detail::sequential_is_heap_until_t<kind>,
            iterator, detail::less, hpx::identity>;
    constexpr auto is_heap_lambda_cost =
        detail::parts_iteration_cost_v<detail::sequential_is_heap_until_t<kind>,
            iterator, lambda_type, hpx::identity>;

    // the vectorpack policies search packs where the iterator allows it, but
    // packs of one element as the element-wise loop does
    auto const find_cost = []<typename Policy, typename Iter>(
                               Policy const&, Iter) {
        return detail::parts_iteration_cost_v<
            detail::sequential_find_t<detail::policy_kind_t<Policy>>, Iter,
            double, hpx::identity>;
    };
    using hpx::execution::par_fixed_size_simd;
    HPX_TEST(same_factor(
        find_cost(par_fixed_size_simd<4>, iterator()), factors::find_kernel));
    HPX_TEST(same_factor(
        find_cost(par_fixed_size_simd<1>, iterator()), factors::find));
    HPX_TEST(same_factor(
        find_cost(par_fixed_size_simd<4>, std::deque<double>::iterator()),
        factors::find));

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EVE)
    // EVE has the kernels for doubles on every target it supports
    HPX_TEST(same_factor(adjacent_find_cost, factors::adjacent_find_kernel));
    HPX_TEST(same_factor(is_heap_cost, factors::is_heap_kernel));
    HPX_TEST(same_factor(
        find_cost(hpx::execution::par_simd, iterator()), factors::find_kernel));
#endif
    HPX_TEST(same_factor(adjacent_find_cost, factors::adjacent_find_kernel) ||
        same_factor(adjacent_find_cost, factors::adjacent_find));
    HPX_TEST(same_factor(is_heap_cost, factors::is_heap_kernel) ||
        same_factor(is_heap_cost, factors::is_heap));
    HPX_TEST(same_factor(adjacent_find_lambda_cost, factors::adjacent_find));
    HPX_TEST(same_factor(is_heap_lambda_cost, factors::is_heap));
}
#endif

int hpx_main()
{
    test_multi_call_sizes();
    test_parts_iteration_cost();
    test_operation_counts();
    test_accesses();
    test_cost_with_time();
#if defined(HPX_HAVE_DATAPAR)
    test_kernel_costs();
#endif
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return task_size_checks::run(hpx_main, argc, argv);
}
