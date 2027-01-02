//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parallel set operations and includes split their inputs into chunks: the
// results have to be those of the standard algorithms however the inputs are
// split, for inputs of different lengths and for runs of equal elements longer
// than a chunk.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <forward_list>
#include <functional>
#include <iostream>
#include <iterator>
#include <random>
#include <ranges>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

// Elements that compare equal are different ones: the results tell which of them
// was taken.
struct item
{
    int value;
    unsigned int id;

    friend bool operator<(item const& x, item const& y)
    {
        return x.value < y.value;
    }
    friend bool operator==(item const&, item const&) = default;
};

template <typename T>
T make_value(int const i)
{
    if constexpr (std::is_same_v<T, std::string>)
    {
        // (sorted as the numbers are, too long for the small string buffer)
        std::string const digits = std::to_string(i);
        return std::string(32 - digits.size(), '0') + digits;
    }
    else if constexpr (std::is_same_v<T, item>)
    {
        return item{i, static_cast<unsigned int>(gen())};
    }
    else
    {
        return static_cast<T>(i);
    }
}

// size sorted elements with the given number of different values
template <typename T>
std::vector<T> make_input(std::size_t const size, int const values)
{
    std::uniform_int_distribution<int> dist(0, values - 1);
    std::vector<T> v(size);
    std::generate(v.begin(), v.end(), [&] { return make_value<T>(dist(gen)); });
    std::sort(v.begin(), v.end());
    return v;
}

template <typename Policy, typename T, typename Comp>
void test_operations(Policy const& policy, std::vector<T> const& a,
    std::vector<T> const& b, Comp const& comp)
{
    auto const test = [&](auto const& parallel, auto const& standard) {
        std::vector<T> expected(a.size() + b.size());
        expected.erase(standard(a.begin(), a.end(), b.begin(), b.end(),
                           expected.begin(), comp),
            expected.end());

        std::vector<T> result(a.size() + b.size());
        result.erase(parallel(policy, a.begin(), a.end(), b.begin(), b.end(),
                         result.begin(), comp),
            result.end());
        HPX_TEST(result == expected);

        // the same as a task
        result.assign(a.size() + b.size(), T());
        auto const last = parallel(policy(hpx::execution::task), a.begin(),
            a.end(), b.begin(), b.end(), result.begin(), comp)
                              .get();
        result.erase(last, result.end());
        HPX_TEST(result == expected);
    };

    test(hpx::set_union, [](auto... args) { return std::set_union(args...); });
    test(hpx::set_intersection,
        [](auto... args) { return std::set_intersection(args...); });
    test(hpx::set_difference,
        [](auto... args) { return std::set_difference(args...); });
    test(hpx::set_symmetric_difference,
        [](auto... args) { return std::set_symmetric_difference(args...); });
}

template <typename Policy, typename T, typename Comp>
void test_includes(Policy const& policy, std::vector<T> const& a,
    std::vector<T> const& b, Comp const& comp)
{
    auto const test = [&](std::vector<T> const& second) {
        bool const expected = std::includes(
            a.begin(), a.end(), second.begin(), second.end(), comp);
        HPX_TEST_EQ(hpx::includes(policy, a.begin(), a.end(), second.begin(),
                        second.end(), comp),
            expected);
        HPX_TEST_EQ(hpx::includes(policy(hpx::execution::task), a.begin(),
                        a.end(), second.begin(), second.end(), comp)
                        .get(),
            expected);
    };

    test(b);

    // a part of the first range, which includes it
    std::vector<T> some;
    std::bernoulli_distribution flip(0.5);
    std::copy_if(a.begin(), a.end(), std::back_inserter(some),
        [&](T const&) { return flip(gen); });
    test(some);

    // only a few of them, which are searched for
    some.clear();
    std::sample(a.begin(), a.end(), std::back_inserter(some), 5, gen);
    test(some);
    if (!some.empty())
    {
        some.insert(some.begin(), some.front());
        test(some);
        some.erase(some.begin());
    }
    some.insert(
        std::upper_bound(some.begin(), some.end(), make_value<T>(3), comp),
        make_value<T>(3));
    test(some);

    // one element more than the first range has of a value
    if (!a.empty())
    {
        std::uniform_int_distribution<std::size_t> dist(0, a.size() - 1);
        auto const range =
            std::equal_range(a.begin(), a.end(), a[dist(gen)], comp);
        some.assign(range.first, range.second);
        test(some);
        some.push_back(some.front());
        test(some);
    }
}

template <typename T, typename Policy>
void test_inputs(Policy const& policy)
{
    constexpr std::size_t sizes[] = {0, 1, 7, 100, 3000};
    for (std::size_t const size1 : sizes)
    {
        for (std::size_t const size2 : sizes)
        {
            // all equal, long runs, hardly any equal ones
            for (int const values : {1, 5, 5000})
            {
                auto const a = make_input<T>(size1, values);
                auto const b = make_input<T>(size2, values);

                // a comparison whose size is known, and one of unknown size
                test_operations(policy, a, b, std::less<T>());
                auto const less = [](T const& x, T const& y) { return x < y; };
                test_operations(policy, a, b, less);

                test_includes(policy, a, b, std::less<T>());
                test_includes(policy, a, b, less);
            }
        }
    }
}

// Compares numbers with keys and keys with each other, but not two numbers.
struct key
{
    int value;
};

struct key_less
{
    bool operator()(int const x, key const y) const
    {
        return x < y.value;
    }
    bool operator()(key const x, int const y) const
    {
        return x.value < y;
    }
    bool operator()(key const x, key const y) const
    {
        return x.value < y.value;
    }
};

// The elements of the first range aren't compared with each other, and the
// ranges don't need random access.
template <typename Policy>
void test_includes_requirements(Policy const& policy)
{
    auto const a = make_input<int>(3000, 500);
    std::forward_list<int> const list(a.begin(), a.end());

    for (std::ptrdiff_t const step : {2, 1000})
    {
        std::vector<key> keys;
        for (std::ptrdiff_t i = 0; i < std::ssize(a); i += step)
        {
            keys.push_back(key{a[static_cast<std::size_t>(i)]});
        }
        std::forward_list<key> const key_list(keys.begin(), keys.end());

        HPX_TEST(hpx::includes(
            policy, a.begin(), a.end(), keys.begin(), keys.end(), key_less()));
        HPX_TEST(hpx::includes(policy, list.begin(), list.end(),
            key_list.begin(), key_list.end(), key_less()));

        // larger than all the others
        keys.push_back(key{5000});
        HPX_TEST(!hpx::includes(
            policy, a.begin(), a.end(), keys.begin(), keys.end(), key_less()));
    }
}

// Parameters asking for two cores, they count how often a chunk size is asked
// for.
struct two_cores
{
    std::atomic<std::size_t>* calls;

    template <typename Executor>
    std::size_t processing_units_count(Executor&&,
        hpx::chrono::steady_duration const&, std::size_t) const noexcept
    {
        return 2;
    }

    template <typename Executor>
    std::size_t get_chunk_size(Executor&&, hpx::chrono::steady_duration const&,
        std::size_t const cores, std::size_t const count) const
    {
        HPX_TEST_EQ(cores, std::size_t(2));
        ++*calls;
        return (count + cores - 1) / cores;
    }
};

template <>
struct hpx::execution::experimental::is_executor_parameters<two_cores>
  : std::true_type
{
};

// Both steps, the operation and the copy of its results, use the parameters of
// the caller.
template <typename Executor>
void test_parameters(Executor const& exec)
{
    std::atomic<std::size_t> calls(0);
    auto const a = make_input<int>(100000, 5000);
    auto const b = make_input<int>(100000, 5000);

    std::vector<int> expected(a.size() + b.size());
    expected.erase(std::set_union(a.begin(), a.end(), b.begin(), b.end(),
                       expected.begin()),
        expected.end());

    std::vector<int> result(a.size() + b.size());
    result.erase(
        hpx::set_union(hpx::execution::par.on(exec).with(two_cores{&calls}),
            a.begin(), a.end(), b.begin(), b.end(), result.begin()),
        result.end());

    HPX_TEST(result == expected);
    HPX_TEST_EQ(calls.load(), std::size_t(2));
}

// Inputs that return their elements by value: the results can't refer to those.
template <typename Policy>
void test_values(Policy const& policy)
{
    std::vector<int> const a = make_input<int>(20011, 5000);
    std::vector<int> const b = make_input<int>(15013, 5000);
    auto const view1 = a | std::views::transform(make_value<std::string>);
    auto const view2 = b | std::views::transform(make_value<std::string>);

    auto const test = [&](auto const& parallel, auto const& standard) {
        std::vector<std::string> expected;
        standard(view1.begin(), view1.end(), view2.begin(), view2.end(),
            std::back_inserter(expected));

        std::vector<std::string> result(a.size() + b.size());
        result.erase(parallel(policy, view1.begin(), view1.end(), view2.begin(),
                         view2.end(), result.begin()),
            result.end());
        HPX_TEST(result == expected);
    };

    test(hpx::set_union, [](auto... args) { std::set_union(args...); });
    test(hpx::set_intersection,
        [](auto... args) { std::set_intersection(args...); });
    test(hpx::set_difference,
        [](auto... args) { std::set_difference(args...); });
    test(hpx::set_symmetric_difference,
        [](auto... args) { std::set_symmetric_difference(args...); });
}

// Inputs whose results don't fit into the caches.
template <typename Policy>
void test_large_inputs(Policy const& policy)
{
    auto const& topo = hpx::threads::create_topology();
    std::size_t const cache_size =
        topo.get_cache_size(topo.get_thread_affinity_mask(0), 3);
    std::size_t const size = cache_size / sizeof(int) + 1000;
    if (size > 20000000)
    {
        return;    // would take too long
    }

    auto const make = [size](int const step) {
        std::vector<int> v(size);
        int value = 0;
        std::ranges::generate(v, [&] {
            value += static_cast<int>(gen() % step);
            return value;
        });
        return v;
    };
    test_operations(policy, make(3), make(4), std::less<int>());
}

// The comparison throws late: where the results are written, if the operation
// runs a second time for that.
template <typename T, typename Policy>
void test_exceptions(Policy const& policy)
{
    auto const a = make_input<T>(10000, 5000);
    auto const b = make_input<T>(10000, 5000);
    std::vector<T> result(a.size() + b.size());

    std::atomic<std::size_t> calls(0);
    std::size_t limit = static_cast<std::size_t>(-1);
    auto const less = [&](T const& x, T const& y) {
        if (++calls > limit)
        {
            throw std::runtime_error("test");
        }
        return x < y;
    };
    auto const run = [&](auto const& p) {
        return hpx::set_union(
            p, a.begin(), a.end(), b.begin(), b.end(), result.begin(), less);
    };

    run(policy);
    limit = calls / 10 * 9;

    auto const test = [&](auto const& f) {
        calls = 0;
        bool caught = false;
        try
        {
            f();
        }
        catch (hpx::exception_list const&)
        {
            caught = true;
        }
        HPX_TEST(caught);
    };
    test([&] { run(policy); });
    test([&] { run(policy(hpx::execution::task)).get(); });
}

template <typename Executor>
void test_executor(Executor const& exec)
{
    namespace ex = hpx::execution::experimental;

    auto const policy = hpx::execution::par.on(exec);
    test_inputs<int>(policy);
    test_inputs<int>(policy.with(ex::static_chunk_size(1)));
    test_inputs<int>(policy.with(ex::static_chunk_size(97)));
    test_inputs<int>(policy.with(ex::auto_chunk_size()));
    test_inputs<int>(policy.with(ex::guided_chunk_size(10)));
    test_inputs<std::string>(policy.with(ex::static_chunk_size(97)));
    test_inputs<item>(policy);
    test_inputs<item>(policy.with(ex::static_chunk_size(97)));
    test_inputs<int>(policy.with(ex::num_cores(2)));
    test_includes_requirements(policy);
    test_includes_requirements(policy.with(ex::static_chunk_size(97)));
    test_values(policy.with(ex::static_chunk_size(97)));
    test_large_inputs(policy);
    test_exceptions<int>(policy.with(ex::static_chunk_size(97)));
    test_exceptions<item>(policy.with(ex::static_chunk_size(97)));

    if (hpx::get_num_worker_threads() > 1)
    {
        test_parameters(exec);
    }
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
    {
        seed = vm["seed"].as<unsigned int>();
    }
    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    test_executor(hpx::execution::parallel_executor());
    test_executor(
        hpx::execution::experimental::shared_suspending_fork_join_executor());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("seed,s", value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.os_threads=4"};

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
