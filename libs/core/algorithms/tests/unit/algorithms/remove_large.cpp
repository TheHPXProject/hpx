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
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <ctime>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <type_traits>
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

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.contains("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;

    test_remove_large<int>(1000);
    test_remove_large<int>(1000000);
    test_remove_large<std::string>(100000);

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
