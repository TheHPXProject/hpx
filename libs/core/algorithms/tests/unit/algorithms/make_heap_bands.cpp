//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::make_heap handles the nodes in bands of levels, whose height depends on
// how long a comparison takes. Test heaps of all kinds of sizes with
// comparisons whose time is known or not, on several executors and with
// different chunk sizes.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <functional>
#include <iostream>
#include <random>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

///////////////////////////////////////////////////////////////////////////////
template <typename Policy, typename T, typename Comp>
void test_heap(Policy const& policy, std::vector<T> const& values, Comp comp)
{
    std::vector<T> sorted = values;
    std::sort(sorted.begin(), sorted.end());

    auto const test_result = [&](std::vector<T>& heap) {
        HPX_TEST(std::is_heap(heap.begin(), heap.end(), comp));
        std::sort(heap.begin(), heap.end());
        HPX_TEST(heap == sorted);
    };

    std::vector<T> heap = values;
    hpx::make_heap(policy, heap.begin(), heap.end(), comp);
    test_result(heap);

    heap = values;
    hpx::make_heap(policy(hpx::execution::task), heap.begin(), heap.end(), comp)
        .get();
    test_result(heap);
}

template <typename Policy>
void test_comparisons(Policy const& policy, std::size_t const size)
{
    // many equal elements, too
    std::uniform_int_distribution<int> dist(0, static_cast<int>(2 * size) + 1);
    std::vector<int> values(size);
    std::generate(values.begin(), values.end(), [&] { return dist(gen); });

    auto const less = [](auto const& lhs, auto const& rhs) {
        return lhs < rhs;
    };
    test_heap(policy, values, std::less<>());
    test_heap(policy, values, less);
    test_heap(
        policy, values, hpx::timed_task(less, std::chrono::nanoseconds(1)));
    test_heap(
        policy, values, hpx::timed_task(less, std::chrono::microseconds(10)));

    std::vector<std::string> strings(size);
    std::transform(values.begin(), values.end(), strings.begin(),
        [](int const value) { return std::to_string(value); });
    test_heap(policy, strings, std::less<>());
}

template <typename Policy>
void test_sizes(Policy const& policy)
{
    for (std::size_t size = 0; size != 40; ++size)
    {
        test_comparisons(policy, size);
    }
    for (std::size_t size = 64; size <= 16384; size *= 4)
    {
        test_comparisons(policy, size - 1);
        test_comparisons(policy, size);
        test_comparisons(policy, size + 1);
        test_comparisons(
            policy, std::uniform_int_distribution(size, 2 * size)(gen));
    }
}

template <typename Executor>
void test_executor(Executor const& exec)
{
    using hpx::execution::experimental::static_chunk_size;

    auto const policy = hpx::execution::par.on(exec);
    test_sizes(policy);
    test_sizes(policy.with(static_chunk_size(1)));
    test_sizes(policy.with(static_chunk_size(100)));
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
    test_executor(hpx::execution::sequenced_executor());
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

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
