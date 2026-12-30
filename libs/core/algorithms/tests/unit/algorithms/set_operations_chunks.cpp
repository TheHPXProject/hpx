//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parallel set operations split their inputs into chunks: the results have
// to be those of the standard algorithms however the inputs are split, for
// inputs of different lengths and for runs of equal elements longer than a
// chunk.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <iostream>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

template <typename T>
T make_value(int const i)
{
    if constexpr (std::is_same_v<T, std::string>)
    {
        // (sorted as the numbers are, too long for the small string buffer)
        std::string const digits = std::to_string(i);
        return std::string(32 - digits.size(), '0') + digits;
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
                test_operations(
                    policy, a, b, [](T const& x, T const& y) { return x < y; });
            }
        }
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
    test_inputs<int>(policy.with(ex::num_cores(2)));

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
