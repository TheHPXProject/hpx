//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Large inputs: each part of a parallel remove_if keeps some of its elements,
// which then move together. That happens in parallel for enough elements, on
// the calling thread for fewer, and the elements removed before a part decide
// how its elements move. The result must be the one of std::remove_if.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/runtime.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <ctime>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

unsigned int seed = static_cast<unsigned int>(std::time(nullptr));

int value_of(int v)
{
    return v;
}

// (the number is at the start of the string)
int value_of(std::string const& s)
{
    return std::stoi(s);
}

template <typename T>
T make_value(int v)
{
    if constexpr (std::is_same_v<T, std::string>)
    {
        // (longer than the small string buffer)
        return std::to_string(v) + " is a value of a test of remove_if";
    }
    else
    {
        return static_cast<T>(v);
    }
}

// the elements are the numbers 0, 1, ...: the result shows their order
template <typename T, typename ExPolicy, typename Removed>
void test_remove_large(
    ExPolicy const& policy, std::size_t size, Removed const& removed)
{
    std::vector<int> numbers(size);
    std::iota(numbers.begin(), numbers.end(), 0);

    std::vector<T> c(size);
    std::transform(numbers.begin(), numbers.end(), c.begin(), &make_value<T>);
    std::vector<T> expected = c;

    auto const pred = [&](T const& t) { return removed(value_of(t)); };
    auto const expected_end =
        std::remove_if(expected.begin(), expected.end(), pred);
    expected.erase(expected_end, expected.end());

    auto const compare = [&](auto const end) {
        HPX_TEST_EQ(static_cast<std::size_t>(end - c.begin()), expected.size());
        HPX_TEST(std::equal(c.begin(), end, expected.begin(), expected.end()));
    };

    if constexpr (hpx::is_async_execution_policy_v<ExPolicy>)
    {
        compare(hpx::remove_if(policy, c.begin(), c.end(), pred).get());
    }
    else
    {
        compare(hpx::remove_if(policy, c.begin(), c.end(), pred));
    }
}

template <typename T, typename ExPolicy>
void test_remove_large(ExPolicy const& policy, std::size_t size)
{
    // random elements: 1, 50 and 99 of 100
    std::vector<unsigned char> percent(size);
    std::mt19937 gen(seed);
    std::uniform_int_distribution<int> dist(0, 99);
    std::generate(percent.begin(), percent.end(),
        [&] { return static_cast<unsigned char>(dist(gen)); });
    for (int const p : {1, 50, 99})
    {
        test_remove_large<T>(policy, size,
            [&](int i) { return percent[static_cast<std::size_t>(i)] < p; });
    }

    // whole parts: the first or the last half, the middle, all but the last
    // element, all, none
    int const n = static_cast<int>(size);
    test_remove_large<T>(policy, size, [=](int i) { return i < n / 2; });
    test_remove_large<T>(policy, size, [=](int i) { return i >= n / 2; });
    test_remove_large<T>(
        policy, size, [=](int i) { return i >= n / 4 && i < n / 2; });
    test_remove_large<T>(policy, size, [=](int i) { return i != n - 1; });
    test_remove_large<T>(policy, size, [](int) { return true; });
    test_remove_large<T>(policy, size, [](int) { return false; });
}

template <typename T>
void test_remove_large(std::size_t size)
{
    using namespace hpx::execution;

    // (with two cores the elements move in parallel from fewer elements up)
    hpx::execution::experimental::num_cores const two_cores(2);
    test_remove_large<T>(par, size);
    test_remove_large<T>(par_unseq, size);
    test_remove_large<T>(par.with(two_cores), size);
    test_remove_large<T>(par(task), size);
    test_remove_large<T>(
        par.on(hpx::execution::parallel_executor{}).with(two_cores), size);
}

// the elements of a std::vector<bool> share words, also those of two parts
void test_remove_bool()
{
    using namespace hpx::execution;

    std::vector<bool> c(100003);
    std::mt19937 gen(seed);
    std::generate(c.begin(), c.end(), [&] { return (gen() & 1) != 0; });
    auto const kept =
        static_cast<std::size_t>(std::count(c.begin(), c.end(), true));

    for (std::size_t const chunk : {1, 7, 100, 1001})
    {
        std::vector<bool> d = c;
        auto const end = hpx::remove(
            par.with(hpx::execution::experimental::static_chunk_size(chunk)),
            d.begin(), d.end(), false);
        HPX_TEST_EQ(static_cast<std::size_t>(end - d.begin()), kept);
        HPX_TEST(std::all_of(d.begin(), end, [](bool const b) { return b; }));
    }
}

// a predicate whose result only converts to bool explicitly
struct explicit_bool
{
    bool value;

    explicit operator bool() const
    {
        return value;
    }
};

void test_remove_explicit_bool()
{
    using namespace hpx::execution;

    std::vector<int> c(10000);
    std::iota(c.begin(), c.end(), 0);
    auto const odd = [](int const i) { return explicit_bool{i % 2 != 0}; };
    auto const test = [&](auto const& policy) {
        std::vector<int> d = c;
        auto const end = hpx::remove_if(policy, d.begin(), d.end(), odd);
        HPX_TEST_EQ(end - d.begin(), 5000);
        HPX_TEST(std::all_of(d.begin(), end,
            [n = 0](int const i) mutable { return i == 2 * n++; }));
    };
    test(seq);
    test(par);
}

// elements that can be assigned but not constructed from another one, and an
// iterator that swaps them itself
struct assign_only
{
    int value = 0;

    assign_only() = default;
    assign_only(assign_only&&) = delete;
    assign_only& operator=(assign_only&&) = default;
};

struct swapping_iterator
  : hpx::util::iterator_adaptor<swapping_iterator, assign_only*>
{
    using base_type =
        hpx::util::iterator_adaptor<swapping_iterator, assign_only*>;

    swapping_iterator() = default;
    explicit swapping_iterator(assign_only* p)
      : base_type(p)
    {
    }

    // (that of the base returns a proxy, a std::random_access_iterator has to
    // return a reference)
    assign_only& operator[](std::ptrdiff_t const n) const
    {
        return this->base()[n];
    }

    friend void iter_swap(
        swapping_iterator const& a, swapping_iterator const& b) noexcept
    {
        std::swap(a->value, b->value);
    }
};

void test_remove_iter_swap()
{
    using namespace hpx::execution;
    static_assert(std::random_access_iterator<swapping_iterator> &&
        std::indirectly_swappable<swapping_iterator>);

    // (enough elements for the parallel moves on two cores)
    std::vector<assign_only> c(1000000);
    std::for_each(
        c.begin(), c.end(), [n = 0](assign_only& a) mutable { a.value = n++; });
    auto const end =
        hpx::remove_if(par.with(hpx::execution::experimental::num_cores(2)),
            swapping_iterator(c.data()), swapping_iterator(c.data() + c.size()),
            [](assign_only const& a) { return a.value % 3 == 0; });
    HPX_TEST_EQ(end - swapping_iterator(c.data()), 666666);
    HPX_TEST(std::all_of(
        c.data(), c.data() + 666666, [n = 0](assign_only const& a) mutable {
            int const expected = n / 2 * 3 + n % 2 + 1;
            ++n;
            return a.value == expected;
        }));
}

// The jobs that move the elements run on as many cores as the parts do.
std::atomic<std::size_t> most_cores(0);

struct recording_executor : hpx::execution::parallel_executor
{
    void record() const
    {
        std::size_t const cores = this->get_num_cores();
        std::size_t most = most_cores;
        while (most < cores && !most_cores.compare_exchange_weak(most, cores))
        {
        }
    }

    template <typename F, typename Shape, typename... Ts>
        requires(!std::is_integral_v<Shape>)
    decltype(auto) bulk_sync_execute(
        F&& f, Shape const& shape, Ts&&... ts) const
    {
        record();
        return hpx::execution::parallel_executor::bulk_sync_execute(
            std::forward<F>(f), shape, std::forward<Ts>(ts)...);
    }

    template <typename F, typename Graph, typename... Ts>
    void bulk_sync_execute_dependent(
        F&& f, Graph const& graph, Ts&&... ts) const
    {
        record();
        hpx::execution::parallel_executor::bulk_sync_execute_dependent(
            std::forward<F>(f), graph, std::forward<Ts>(ts)...);
    }
};

template <>
struct hpx::execution::experimental::is_bulk_two_way_executor<
    recording_executor> : std::true_type
{
};

void test_remove_num_cores()
{
    using namespace hpx::execution;

    // (the runtime may have one worker thread only)
    std::size_t const cores =
        (std::min) (std::size_t(2), hpx::get_os_thread_count());
    auto const policy = par.on(recording_executor{})
                            .with(hpx::execution::experimental::num_cores(2));

    std::vector<int> c(1000000);
    std::iota(c.begin(), c.end(), 0);
    auto end = hpx::remove_if(
        policy, c.begin(), c.end(), [](int const i) { return i % 2 != 0; });
    HPX_TEST_EQ(end - c.begin(), 500000);
    HPX_TEST_EQ(most_cores.exchange(0), cores);

    std::transform(c.begin(), c.end(), c.begin(),
        [i = 0](int) mutable { return i++ / 2; });
    end = hpx::unique(policy, c.begin(), c.end());
    HPX_TEST_EQ(end - c.begin(), 500000);
    HPX_TEST_EQ(most_cores.exchange(0), cores);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.contains("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;

    test_remove_large<int>(1000);
    test_remove_large<int>(1000000);
    test_remove_large<std::string>(100000);
    test_remove_bool();
    test_remove_explicit_bool();
    test_remove_iter_swap();
    test_remove_num_cores();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // add command line option which controls the random number generator seed
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    // By default this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
