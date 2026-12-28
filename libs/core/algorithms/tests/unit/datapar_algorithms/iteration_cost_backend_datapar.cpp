//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A datapar backend from outside HPX gives the time of the iterations of its
// loops (parts_iteration_cost, iteration_cost::time): the executor parameters
// get that time for the policies of this backend, also if nothing is known
// about the function and the iterators, and what they got before for all
// others.

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace ex = hpx::execution;
namespace detail = hpx::parallel::detail;
namespace factors = hpx::experimental::iteration_factors;

///////////////////////////////////////////////////////////////////////////////
// a backend without packs
struct test_backend
{
};

template <>
struct hpx::parallel::traits::is_datapar_backend<test_backend> : std::true_type
{
};

template <>
struct hpx::parallel::traits::datapar_backend_traits<test_backend>
{
    static constexpr bool has_fast_pack_operations = false;
    static constexpr bool has_fast_interleave = false;
    static constexpr bool has_bitonic_network = false;

    template <typename T>
    static constexpr bool has_packs_of = false;

    template <typename T>
    static constexpr bool loads_value_type = false;

    template <typename T>
    static constexpr bool stores_value_type = false;
};

template <bool Vectorpack, bool Unsequenced, std::size_t Lanes>
using test_kind =
    detail::policy_kind<Vectorpack, Unsequenced, Lanes, test_backend>;

constexpr std::int64_t for_each_time = 2000;
constexpr std::int64_t find_if_time = 3000;
constexpr std::int64_t reduce_time = 4000;
constexpr std::int64_t scan_time = 5000;
constexpr std::int64_t scan_core_cost = 90;
constexpr std::int64_t copy_time = 6000;
constexpr std::int64_t fill_time = 7000;
constexpr std::int64_t iota_time = 8000;
constexpr std::int64_t reverse_time = 9000;
constexpr std::int64_t swap_ranges_time = 10000;
constexpr std::int64_t replace_if_time = 11000;
constexpr std::int64_t replace_copy_if_time = 12000;
constexpr std::int64_t fill_string_time = 13000;
constexpr std::int64_t search_n_time = 14000;
constexpr std::int64_t search_n_core_cost = 80;
constexpr std::int64_t find_first_of_time = 15000;

template <bool V, bool U, std::size_t N, typename Iter, typename F,
    typename Proj>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::util::loop_n_t<test_kind<V, U, N>>, Iter, F, Proj>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(for_each_time)};
};

template <bool V, bool U, std::size_t N, typename Iter, typename F,
    typename Proj>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_find_if_t<test_kind<V, U, N>>, Iter, F,
    Proj>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(find_if_time)};
};

template <bool V, bool U, std::size_t N, typename Iter, typename T,
    typename Reduce>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_reduce_t<test_kind<V, U, N>>, Iter, T,
    Reduce>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(reduce_time)};
};

// (the first step of the scans runs no unsequenced loops, also for par_unseq)
template <bool V, std::size_t N, typename Iter, typename OutIter, typename Op>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_inclusive_scan_n_t<
        test_kind<V, false, N>>,
    Iter, OutIter, Op>
{
    static constexpr factors::iteration_cost value{
        .core_cost = std::chrono::nanoseconds(scan_core_cost),
        .time = hpx::chrono::picoseconds(scan_time)};
};

template <bool V, bool U, std::size_t N, typename InIter, typename OutIter>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::util::copy_n_t<test_kind<V, U, N>>, InIter, OutIter>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(copy_time)};
};

template <bool V, bool U, std::size_t N, typename Iter, typename T>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_fill_n_t<test_kind<V, U, N>>, Iter, T>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(fill_time)};
};

// (a string literal reaches the loop as a pointer)
template <bool V, bool U, std::size_t N, typename Iter>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_fill_n_t<test_kind<V, U, N>>, Iter,
    char const*>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(fill_string_time)};
};

// an iteration of these compares an element with several others
template <bool V, bool U, std::size_t N, typename Iter, typename Pred,
    typename Proj>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_search_n_t<test_kind<V, U, N>>, Iter,
    Pred, Proj>
{
    static constexpr factors::iteration_cost value{
        .core_cost = std::chrono::nanoseconds(search_n_core_cost),
        .time = hpx::chrono::picoseconds(search_n_time)};
};

template <bool V, bool U, std::size_t N, typename Iter1, typename Iter2,
    typename Pred, typename Proj1, typename Proj2>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_find_first_of_t<test_kind<V, U, N>>,
    Iter1, Iter2, Pred, Proj1, Proj2>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(find_first_of_time)};
};

template <bool V, bool U, std::size_t N, typename Iter, typename T>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_iota_n_t<test_kind<V, U, N>>, Iter, T>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(iota_time)};
};

template <bool V, bool U, std::size_t N, typename Iter>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_reverse_n_t<test_kind<V, U, N>>, Iter>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(reverse_time)};
};

template <bool V, bool U, std::size_t N, typename Iter1, typename Iter2>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_swap_ranges_n_t<test_kind<V, U, N>>,
    Iter1, Iter2>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(swap_ranges_time)};
};

// The same for replace_if and replace_copy_if with a predicate of our own and
// any backend: par_simd runs their datapar kernels.
struct equals_two
{
    template <typename T>
    constexpr auto operator()(T const& t) const
    {
        return t == T(2);
    }
};

template <typename Kind, typename Iter, typename Proj>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_replace_if_t<Kind>, Iter, equals_two,
    Proj>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(replace_if_time)};
};

template <typename Kind, typename Iter, typename Proj>
struct hpx::parallel::detail::parts_iteration_cost<
    hpx::parallel::detail::sequential_replace_copy_if_t<Kind>, Iter, equals_two,
    Proj>
{
    static constexpr factors::iteration_cost value{
        .time = hpx::chrono::picoseconds(replace_copy_if_time)};
};

///////////////////////////////////////////////////////////////////////////////
// keeps the timing of the first loop of an algorithm
struct recorder
{
    using uses_task_size = std::true_type;

    hpx::threads::task_size_and_time* timing;

    template <typename Executor, typename F>
    hpx::chrono::steady_duration measure_iteration(
        Executor&&, F&& f, std::size_t) const
    {
        if (timing->size == hpx::threads::task_size::unknown)
        {
            *timing = hpx::traits::get_task_timing<std::decay_t<F>>::call(f);
        }
        return std::chrono::nanoseconds(1);
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<recorder>
  : std::true_type
{
};

template <typename Policy, typename Run>
hpx::threads::task_size_and_time timing_of(Policy const& policy, Run&& run)
{
    hpx::threads::task_size_and_time timing;
    run(policy(recorder{&timing}));
    return timing;
}

auto const host = [](recorder r) { return ex::par.with(r); };
auto const backend = [](recorder r) { return ex::par.with(r, test_backend{}); };

template <typename Run>
void test_time(Run&& run, std::int64_t const time, std::int64_t const core_cost)
{
    auto const timing = timing_of(backend, run);
    HPX_TEST_EQ(timing.time.count(), time);
    HPX_TEST_EQ(timing.core_cost.count(), core_cost);
    HPX_TEST_EQ(timing.bytes, std::size_t(0));

    HPX_TEST_NEQ(timing_of(host, run).time.count(), time);
}

void test_costs()
{
    std::vector<int> c(10007, 1);
    std::vector<int> d(c.size());

    // functions nothing is known about
    test_time(
        [&](auto&& policy) {
            hpx::for_each(policy, c.begin(), c.end(), [](int& i) { i = 1; });
        },
        for_each_time, 0);
    test_time(
        [&](auto&& policy) {
            HPX_TEST(hpx::find_if(policy, c.begin(), c.end(),
                         [](int i) { return i == 2; }) == c.end());
        },
        find_if_time, 0);

    // iterations that compare an element with several others: the time is that
    // of the iteration
    test_time(
        [&](auto&& policy) {
            HPX_TEST(
                hpx::search_n(policy, c.begin(), c.end(), 3, 2) == c.end());
        },
        search_n_time, search_n_core_cost);
    std::vector<int> const values = {2, 3, 4};
    test_time(
        [&](auto&& policy) {
            HPX_TEST(hpx::find_first_of(policy, c.begin(), c.end(),
                         values.begin(), values.end()) == c.end());
        },
        find_first_of_time, 0);

    // iterators that compute their elements
    auto const next = [](auto it) { return *it + 1; };
    hpx::util::transform_iterator const first(c.begin(), next);
    hpx::util::transform_iterator const last(c.end(), next);
    test_time(
        [&](auto&& policy) {
            HPX_TEST(hpx::find_if(policy, first, last,
                         [](int i) { return i == 1; }) == last);
        },
        find_if_time, 0);

    // operations whose time follows from their bytes otherwise
    test_time(
        [&](auto&& policy) {
            HPX_TEST_EQ(hpx::reduce(policy, c.begin(), c.end(), 0),
                static_cast<int>(c.size()));
        },
        reduce_time, 0);
    test_time(
        [&](auto&& policy) {
            hpx::inclusive_scan(policy, c.begin(), c.end(), d.begin());
            HPX_TEST_EQ(d.back(), static_cast<int>(c.size()));
        },
        scan_time, scan_core_cost);

    auto const scan = timing_of(
        [](recorder r) { return ex::par_unseq.with(r, test_backend{}); },
        [&](auto&& policy) {
            hpx::inclusive_scan(policy, c.begin(), c.end(), d.begin());
        });
    HPX_TEST_EQ(scan.time.count(), scan_time);
    HPX_TEST_EQ(scan.core_cost.count(), scan_core_cost);

    // a function that gives its own time
    test_time(
        [&](auto&& policy) {
            hpx::for_each(policy, c.begin(), c.end(),
                hpx::timed_task(
                    [](int& i) { i = 1; }, std::chrono::nanoseconds(10)));
        },
        for_each_time, 0);
}

// loops whose size follows from what they do with their elements otherwise
void test_element_loops()
{
    std::vector<int> c(10007, 1);
    std::vector<int> d(c.size());

    test_time(
        [&](auto&& policy) {
            hpx::copy(policy, c.begin(), c.end(), d.begin());
            HPX_TEST(c == d);
        },
        copy_time, 0);
    test_time(
        [&](auto&& policy) {
            hpx::fill(policy, d.begin(), d.end(), 3);
            HPX_TEST_EQ(d.back(), 3);
        },
        fill_time, 0);
    std::vector<std::string> strings(c.size());
    test_time(
        [&](auto&& policy) {
            hpx::fill(policy, strings.begin(), strings.end(), "text");
            HPX_TEST_EQ(strings.back(), std::string("text"));
        },
        fill_string_time, 0);
    test_time(
        [&](auto&& policy) {
            hpx::iota(policy, c.begin(), c.end(), 0);
            HPX_TEST_EQ(c.back(), 10006);
        },
        iota_time, 0);
    test_time(
        [&](auto&& policy) {
            hpx::iota(c.begin(), c.end(), 0);
            hpx::reverse(policy, c.begin(), c.end());
            HPX_TEST_EQ(c.front(), 10006);
        },
        reverse_time, 0);
    test_time(
        [&](auto&& policy) {
            hpx::fill(c.begin(), c.end(), 4);
            hpx::fill(d.begin(), d.end(), 5);
            hpx::swap_ranges(policy, c.begin(), c.end(), d.begin());
            HPX_TEST_EQ(c.back(), 5);
            HPX_TEST_EQ(d.back(), 4);
        },
        swap_ranges_time, 0);
}

template <typename Policy>
void test_replace(Policy const& policy)
{
    std::vector<int> c(10007, 2);
    std::vector<int> d(c.size());

    auto const copy_if = timing_of(policy, [&](auto&& p) {
        hpx::replace_copy_if(p, c.begin(), c.end(), d.begin(), equals_two{}, 3);
    });
    HPX_TEST_EQ(copy_if.time.count(), replace_copy_if_time);
    HPX_TEST_EQ(d.back(), 3);

    auto const in_place = timing_of(policy, [&](auto&& p) {
        hpx::replace_if(p, c.begin(), c.end(), equals_two{}, 3);
    });
    HPX_TEST_EQ(in_place.time.count(), replace_if_time);
    HPX_TEST_EQ(c.back(), 3);
}

int hpx_main()
{
    test_costs();
    test_element_loops();
    test_replace(host);
    test_replace([](recorder r) { return ex::par_simd.with(r); });
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
