//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Some algorithms launch single tasks through the executor's async_execute
// instead of running loops. An executor may call the function of a task with
// copies of the arguments (as parallel_executor does) or with the arguments
// as they were passed (as suspending_fork_join_executor does). The algorithms
// have to compile, and to give the same results, with both, for policies and
// function objects that are temporaries, variables, or constants.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iostream>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

std::vector<int> random_values(std::size_t const n)
{
    std::uniform_int_distribution<int> dist(0, 1000);
    std::vector<int> v(n);
    std::generate(v.begin(), v.end(), [&] { return dist(gen); });
    return v;
}

// Calls the algorithm and returns its result, once it is available.
template <typename F>
auto run(F&& f)
{
    if constexpr (std::is_void_v<std::invoke_result_t<F>>)
    {
        f();
    }
    else
    {
        auto result = f();
        if constexpr (requires { result.get(); })
            return result.get();
        else
            return result;
    }
}

///////////////////////////////////////////////////////////////////////////////
template <typename Policy>
void test_sorting(Policy&& policy, std::size_t const n)
{
    std::vector<int> const values = random_values(n);
    std::vector<int> expected = values;
    std::sort(expected.begin(), expected.end());
    auto const middle = static_cast<std::ptrdiff_t>(n / 2);

    {
        std::vector<int> v = values;
        run([&] { return hpx::sort(policy, v.begin(), v.end()); });
        HPX_TEST(v == expected);
    }
    {
        std::vector<int> v = values;
        run([&] {
            return hpx::partial_sort(
                policy, v.begin(), v.begin() + middle, v.end());
        });
        HPX_TEST(std::equal(v.begin(), v.begin() + middle, expected.begin()));
    }
    {
        std::vector<int> v(n);
        run([&] {
            return hpx::partial_sort_copy(
                policy, values.begin(), values.end(), v.begin(), v.end());
        });
        HPX_TEST(v == expected);
    }
    {
        std::vector<int> keys = values;
        std::vector<int> v = values;
        run([&] {
            return hpx::experimental::sort_by_key(
                policy, keys.begin(), keys.end(), v.begin());
        });
        HPX_TEST(keys == expected);
        HPX_TEST(v == expected);
    }
}

template <typename Policy, typename Compare, typename Func>
void test_reduce_by_key(
    Policy&& policy, std::size_t const n, Compare&& comp, Func&& func)
{
    std::vector<int> keys = random_values(n);
    std::sort(keys.begin(), keys.end());
    std::vector<int> const values = random_values(n);

    std::vector<int> expected_keys, expected_values;
    for (std::size_t i = 0; i != n; ++i)
    {
        if (i == 0 || keys[i] != keys[i - 1])
        {
            expected_keys.push_back(keys[i]);
            expected_values.push_back(values[i]);
        }
        else
        {
            expected_values.back() += values[i];
        }
    }

    std::vector<int> keys_out(n), values_out(n);
    auto const result = run([&] {
        return hpx::experimental::reduce_by_key(std::forward<Policy>(policy),
            keys.begin(), keys.end(), values.begin(), keys_out.begin(),
            values_out.begin(), std::forward<Compare>(comp),
            std::forward<Func>(func));
    });
    auto const count = static_cast<std::ptrdiff_t>(expected_keys.size());
    HPX_TEST(result.in == keys_out.begin() + count);
    HPX_TEST(result.out == values_out.begin() + count);

    keys_out.resize(expected_keys.size());
    values_out.resize(expected_values.size());
    HPX_TEST(keys_out == expected_keys);
    HPX_TEST(values_out == expected_values);
}

template <typename Policy>
void test_policy(Policy policy)
{
    for (std::size_t const n : {0, 1, 2, 1000, 300000})
    {
        test_sorting(policy, n);

        std::equal_to<> comp;
        std::plus<> const func;
        test_reduce_by_key(policy, n, comp, func);
        test_reduce_by_key(std::as_const(policy), n, std::equal_to<>{}, func);
        test_reduce_by_key(Policy(policy), n, comp, std::plus<>{});
    }
}

template <typename Executor>
void test_executor(Executor const& exec)
{
    test_policy(hpx::execution::par.on(exec));
    test_policy(hpx::execution::par(hpx::execution::task).on(exec));
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    using namespace hpx::execution::experimental;

    test_executor(hpx::execution::parallel_executor());
    test_executor(shared_suspending_fork_join_executor());
    test_executor(suspending_fork_join_executor());
    test_executor(annotating_executor(
        hpx::execution::parallel_executor(), "task_executors"));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("seed,s",
        hpx::program_options::value<unsigned int>(),
        "the random number generator seed to use for this run");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
