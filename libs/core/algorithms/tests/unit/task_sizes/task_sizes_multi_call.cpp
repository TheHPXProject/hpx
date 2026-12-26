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
#include <ratio>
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
// minmax_element's element-wise loop has 8 times the run time of the int it
// reads (see hpx::experimental::iteration_factors::minmax_element), 1 ns: a
// chunk of 100 iterations is small and the worker's call of 100 chunks
// medium.
#if defined(HPX_HAVE_DATAPAR)
// Where the parts run the datapar kernel instead (contiguous builtin elements,
// see the specialization of hpx::parallel::detail::parts_iteration_factor in
// hpx/parallel/datapar/minmax.hpp), an iteration has the run time of its int,
// as for min_element.
#endif
//
// The sizes are counted when the scheduler creates a thread (see
// task_size_checks.hpp). The task policy makes the algorithms asynchronous,
// they return a future: with a synchronous policy, the executor would run the
// queue of the calling thread inline instead of creating a thread for it, and
// with a single worker that is the only queue, so no thread would be counted.
#if defined(HPX_HAVE_DATAPAR)
// Whether the parts_iteration_factor Parts names a factor: a template, so
// that a Parts without one (a kernel that doesn't apply) gives false instead
// of an ill-formed requires-expression.
template <typename Parts>
inline constexpr bool has_parts_factor = requires { typename Parts::factor; };

// Whether Parts names Factor as its factor. A function template, so that
// Parts::factor is looked up only where Parts names one: in a function that
// isn't a template, the discarded branch of an if constexpr is still checked.
template <typename Parts, typename Factor>
constexpr bool parts_factor_is()
{
    if constexpr (has_parts_factor<Parts>)
    {
        return std::is_same_v<typename Parts::factor, Factor>;
    }
    else
    {
        return false;
    }
}
#endif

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
    std::deque<int> const d(10000, 1);
    check_only_size(
        [&] { hpx::minmax_element(by_100, d.begin(), d.end()).get(); },
        task_size::medium);

#if defined(HPX_HAVE_DATAPAR)
    // on a vector the parts take the kernel where it applies (contiguous
    // builtin elements), else the element-wise loop
    namespace detail = hpx::parallel::detail;
    constexpr bool minmax_kernel =
        has_parts_factor<detail::parts_iteration_factor<
            detail::sequential_minmax_element_t<
                detail::policy_kind_t<std::decay_t<decltype(by_100)>>>,
            std::vector<int>::iterator, detail::less, hpx::identity>>;
    check_only_size(
        [&] { hpx::minmax_element(by_100, v.begin(), v.end()).get(); },
        minmax_kernel ? task_size::small_ : task_size::medium);
#else
    check_only_size(
        [&] { hpx::minmax_element(by_100, v.begin(), v.end()).get(); },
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

// a dispatch point whose parts run a loop with a factor of its own
struct test_parts
{
};

template <>
struct hpx::parallel::detail::parts_iteration_factor<test_parts>
{
    using factor = std::ratio<1, 2>;
};

// task_size_of_parts_iteration takes the factor of the loop the parts run
// where it has one, else the algorithm's factor
void test_parts_iteration_factor()
{
    namespace detail = hpx::parallel::detail;
    using argument = detail::task_size_argument_t<double*, hpx::identity>;

    double const element = 0.0;
    auto const with_parts =
        detail::task_size_of_parts_iteration<par_policy, void, std::ratio<3>,
            detail::parts_iteration_factor<test_parts>, argument, argument>(
            std::less<>(), &element);
    HPX_TEST_EQ(with_parts.factor, 0.5f);

    auto const without_parts =
        detail::task_size_of_parts_iteration<par_policy, void, std::ratio<3>,
            detail::parts_iteration_factor<int>, argument, argument>(
            std::less<>(), &element);
    HPX_TEST_EQ(without_parts.factor, 3.0f);
}

// An operation count (iteration_factors::operations) gives the time of the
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

    static_assert(factors::is_operation_count_v<factors::scan_chain>);
    static_assert(!factors::is_operation_count_v<factors::reduce<int>>);

    int const i = 0;
    auto const ints = detail::task_size_of_iteration_with<par_policy, int*,
        factors::scan_chain, int const&,
        detail::task_size_argument_t<int const*, hpx::identity>>(
        std::plus<>(), &i);
    HPX_TEST_EQ(ints.bytes, std::size_t(8));
    HPX_TEST_EQ(ints.factor, 1.0f);
    HPX_TEST_EQ(ints.operations.count(), std::int64_t(500));

    double const d = 0.0;
    auto const doubles = detail::task_size_of_iteration_with<par_policy,
        double*, factors::scan_chain, double const&,
        detail::task_size_argument_t<double const*, hpx::identity>>(
        std::plus<>(), &d);
    HPX_TEST_EQ(doubles.bytes, std::size_t(16));
    HPX_TEST_EQ(doubles.operations.count(), std::int64_t(1000));

    // the operations reach task_size_chunk_size through the loop body
    hpx::execution::experimental::task_size_chunk_size const chunk_size;
    auto const body = hpx::threads::detail::with_task_size([](int) {}, ints);
    auto const iteration = chunk_size.measure_iteration(
        hpx::execution::par.executor(), body, 1000);
    HPX_TEST(iteration.as_picoseconds() >= hpx::chrono::picoseconds(500));

    // a ratio factor gives no operations
    auto const counted = detail::task_size_of_iteration_with<par_policy, int*,
        factors::count, int const&,
        detail::task_size_argument_t<int const*, hpx::identity>>(
        std::plus<>(), &i);
    HPX_TEST_EQ(counted.operations.count(), std::int64_t(0));

    // an operation of 10 ns called twice per iteration
    using twice =
        factors::operations<std::ratio<2>, std::ratio<1>, std::ratio<1>>;
    auto const timed = hpx::timed_task([](int, int) { return 0; }, 10ns);
    auto const timed_twice =
        detail::task_size_of_iteration_with<par_policy, int*, twice, int const&,
            detail::task_size_argument_t<int const*, hpx::identity>>(timed, &i);
    HPX_TEST_EQ(timed_twice.time.count(), std::int64_t(20000));
    HPX_TEST(timed_twice.size == task_size::nano);

    // with a ratio factor the annotated time is the iteration's, as before
    auto const timed_once = detail::task_size_of_iteration_with<par_policy,
        int*, factors::count, int const&,
        detail::task_size_argument_t<int const*, hpx::identity>>(timed, &i);
    HPX_TEST_EQ(timed_once.time.count(), std::int64_t(10000));
}

#if defined(HPX_HAVE_DATAPAR)
// The factors adjacent_find and is_heap give their parts: the kernel's where
// the kernel applies (contiguous builtin elements and the default
// comparison), else none, so that the algorithm's own factor is taken (a
// lambda, which no kernel knows).
void test_kernel_factors()
{
    namespace detail = hpx::parallel::detail;
    namespace factors = hpx::experimental::iteration_factors;
    using kind =
        detail::policy_kind_t<std::decay_t<decltype(hpx::execution::par)>>;
    using iterator = std::vector<double>::iterator;
    using zip_iterator = hpx::util::zip_iterator<iterator, iterator>;
    auto const lambda = [](double x, double y) { return x == y; };
    using lambda_type = decltype(lambda);

    using adjacent_find_parts = detail::parts_iteration_factor<
        detail::sequential_adjacent_find_t<kind>, zip_iterator,
        hpx::parallel::util::invoke_projected<detail::equal_to, hpx::identity>>;
    using adjacent_find_lambda_parts =
        detail::parts_iteration_factor<detail::sequential_adjacent_find_t<kind>,
            zip_iterator,
            hpx::parallel::util::invoke_projected<lambda_type, hpx::identity>>;
    using is_heap_parts =
        detail::parts_iteration_factor<detail::sequential_is_heap_until_t<kind>,
            iterator, detail::less, hpx::identity>;
    using is_heap_lambda_parts =
        detail::parts_iteration_factor<detail::sequential_is_heap_until_t<kind>,
            iterator, lambda_type, hpx::identity>;

#if defined(HPX_HAVE_DATAPAR_DEFAULT_EVE)
    // EVE has the kernels for doubles on every target it supports
    HPX_TEST(has_parts_factor<adjacent_find_parts>);
    HPX_TEST(has_parts_factor<is_heap_parts>);
#endif
    if constexpr (has_parts_factor<adjacent_find_parts>)
    {
        HPX_TEST((parts_factor_is<adjacent_find_parts,
            factors::adjacent_find_kernel>()));
    }
    if constexpr (has_parts_factor<is_heap_parts>)
    {
        HPX_TEST((parts_factor_is<is_heap_parts, factors::is_heap_kernel>()));
    }
    HPX_TEST(!has_parts_factor<adjacent_find_lambda_parts>);
    HPX_TEST(!has_parts_factor<is_heap_lambda_parts>);
}
#endif

int hpx_main()
{
    test_multi_call_sizes();
    test_parts_iteration_factor();
    test_operation_counts();
#if defined(HPX_HAVE_DATAPAR)
    test_kernel_factors();
#endif
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    return task_size_checks::run(hpx_main, argc, argv);
}
