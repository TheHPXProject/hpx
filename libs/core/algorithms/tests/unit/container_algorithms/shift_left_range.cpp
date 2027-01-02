//  Copyright (c) 2018 Christopher Ogle
//  Copyright (c) 2020 Hartmut Kaiser
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/iterator_support/tests/iter_sent.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <forward_list>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

#include "test_utils.hpp"

constexpr std::size_t ARR_SIZE = 100007;

unsigned int seed;

template <typename IteratorTag>
void test_shift_left_sent(IteratorTag)
{
    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    hpx::ranges::shift_left(
        std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, 0);
    HPX_TEST(std::equal(std::begin(c), std::end(c) - 1, std::begin(d)));

    // shift by a negative number should have no effect
    hpx::ranges::shift_left(
        std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, -4);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    std::size_t n = (std::rand() % (ARR_SIZE - 1)) + 1;
    hpx::ranges::shift_left(
        std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, n);

    std::move(std::begin(d) + static_cast<std::ptrdiff_t>(n), std::end(d) - 1,
        std::begin(d));

    // verify values
    HPX_TEST(std::equal(
        std::begin(c), std::begin(c) + (ARR_SIZE - n - 1), std::begin(d)));

    // ensure shift by more than n does not crash
    hpx::ranges::shift_left(
        std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, ARR_SIZE + 1);
}

template <typename ExPolicy, typename IteratorTag>
void test_shift_left_sent(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    hpx::ranges::shift_left(
        policy, std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, 0);
    HPX_TEST(std::equal(std::begin(c), std::end(c) - 1, std::begin(d)));

    // shift by a negative number should have no effect
    hpx::ranges::shift_left(
        policy, std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, -4);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    std::size_t n = (std::rand() % (ARR_SIZE - 1)) + 1;
    hpx::ranges::shift_left(
        policy, std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, n);

    std::move(std::begin(d) + static_cast<std::ptrdiff_t>(n), std::end(d) - 1,
        std::begin(d));

    // verify values
    HPX_TEST(std::equal(
        std::begin(c), std::begin(c) + (ARR_SIZE - n - 1), std::begin(d)));

    // ensure shift by more than n does not crash
    hpx::ranges::shift_left(policy, std::begin(c),
        sentinel<std::size_t>{*std::rbegin(c)}, ARR_SIZE + 1);
}

template <typename IteratorTag>
void test_shift_left(IteratorTag)
{
    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    hpx::ranges::shift_left(c, 0);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    // shift by a negative number should have no effect
    hpx::ranges::shift_left(c, -4);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    std::size_t n = (std::rand() % ARR_SIZE) + 1;
    hpx::ranges::shift_left(c, n);

    std::move(std::begin(d) + static_cast<std::ptrdiff_t>(n), std::end(d),
        std::begin(d));

    // verify values
    HPX_TEST(std::equal(
        std::begin(c), std::begin(c) + (ARR_SIZE - n), std::begin(d)));

    // ensure shift by more than n does not crash
    hpx::ranges::shift_left(c, ARR_SIZE + 1);
}

template <typename ExPolicy, typename IteratorTag>
void test_shift_left(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    hpx::ranges::shift_left(policy, c, 0);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    // shift by a negative number should have no effect
    hpx::ranges::shift_left(policy, c, -4);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    std::size_t n = (std::rand() % ARR_SIZE) + 1;
    hpx::ranges::shift_left(policy, c, n);

    std::move(std::begin(d) + static_cast<std::ptrdiff_t>(n), std::end(d),
        std::begin(d));

    // verify values
    HPX_TEST(std::equal(
        std::begin(c), std::begin(c) + (ARR_SIZE - n), std::begin(d)));

    // ensure shift by more than n does not crash
    hpx::ranges::shift_left(policy, c, ARR_SIZE + 1);
}

template <typename ExPolicy, typename IteratorTag>
void test_shift_left_async(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    auto fut1 = hpx::ranges::shift_left(policy, c, 0);
    fut1.wait();
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    // shift by a negative number should have no effect
    auto fut2 = hpx::ranges::shift_left(policy, c, -4);
    fut2.wait();
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    std::size_t n = (std::rand() % ARR_SIZE) + 1;
    auto fut3 = hpx::ranges::shift_left(policy, c, n);
    fut3.wait();

    std::move(std::begin(d) + static_cast<std::ptrdiff_t>(n), std::end(d),
        std::begin(d));

    // verify values
    HPX_TEST(std::equal(
        std::begin(c), std::begin(c) + (ARR_SIZE - n), std::begin(d)));

    // ensure shift by more than n does not crash
    auto fut4 = hpx::ranges::shift_left(policy, c, ARR_SIZE + 1);
    fut4.wait();
}

template <typename IteratorTag>
void test_shift_left()
{
    using namespace hpx::execution;

    test_shift_left(IteratorTag());
    test_shift_left(seq, IteratorTag());
    test_shift_left(par, IteratorTag());
    test_shift_left(par_unseq, IteratorTag());

    test_shift_left_async(seq(task), IteratorTag());
    test_shift_left_async(par(task), IteratorTag());

    test_shift_left_sent(IteratorTag());
    test_shift_left_sent(seq, IteratorTag());
    test_shift_left_sent(par, IteratorTag());
    test_shift_left_sent(par_unseq, IteratorTag());
}

void shift_left_test()
{
    test_shift_left<std::random_access_iterator_tag>();
    test_shift_left<std::forward_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////
void test_forward_list_shift_left()
{
    auto test = [](auto policy) {
        for (int const n : {0, 1, 4, 5})
        {
            std::forward_list<int> left{1, 2, 3, 4};
            auto left_result = hpx::ranges::shift_left(policy, left, n);
            auto const left_end = [&] {
                if constexpr (hpx::is_async_execution_policy_v<
                                  decltype(policy)>)
                    return left_result.get();
                else
                    return left_result;
            }();

            HPX_TEST_EQ(
                std::distance(left.begin(), left_end), n < 4 ? 4 - n : 0);
            if (n == 1)
            {
                HPX_TEST((std::vector<int>(left.begin(), left_end) ==
                    std::vector<int>{2, 3, 4}));
            }
            else
            {
                HPX_TEST(left == (std::forward_list<int>{1, 2, 3, 4}));
            }
        }
    };

    test(hpx::execution::seq);
    test(hpx::execution::par);
    test(hpx::execution::par(hpx::execution::task));

    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;
    auto exec = ex::explicit_scheduler_executor(
        ex::thread_pool_policy_scheduler(hpx::launch::async));
    auto policy = hpx::execution::par(hpx::execution::task).on(exec);
    std::forward_list<int> left{1, 2, 3, 4};
    auto left_result = tt::sync_wait(
        ex::just(left.begin(), left.end(), 1) | hpx::shift_left(policy));
    HPX_TEST((std::vector<int>(left.begin(), hpx::get<0>(*left_result)) ==
        std::vector<int>{2, 3, 4}));
}

void test_negative_shift_left()
{
    std::vector<int> const expected{1, 2, 3, 4, 5};

    for (int n : {-1, -2, -100})
    {
        {
            std::vector<int> v = expected;
            auto it = hpx::ranges::shift_left(v, n);
            HPX_TEST(it == v.end());
            HPX_TEST(v == expected);
        }
        {
            std::vector<int> v = expected;
            auto it = hpx::ranges::shift_left(hpx::execution::seq, v, n);
            HPX_TEST(it == v.end());
            HPX_TEST(v == expected);
        }
        {
            std::vector<int> v = expected;
            auto it = hpx::ranges::shift_left(hpx::execution::par, v, n);
            HPX_TEST(it == v.end());
            HPX_TEST(v == expected);
        }
        {
            std::vector<int> v = expected;
            auto it = hpx::ranges::shift_left(
                hpx::execution::par(hpx::execution::task), v, n)
                          .get();
            HPX_TEST(it == v.end());
            HPX_TEST(v == expected);
        }
        {
            std::forward_list<int> fl{1, 2, 3, 4};
            std::forward_list<int> const expected_fl{1, 2, 3, 4};
            auto it = hpx::ranges::shift_left(hpx::execution::par, fl, n);
            HPX_TEST(it == fl.end());
            HPX_TEST(fl == expected_fl);
        }
    }

    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;
    auto exec = ex::explicit_scheduler_executor(
        ex::thread_pool_policy_scheduler(hpx::launch::async));
    auto policy = hpx::execution::par(hpx::execution::task).on(exec);

    std::vector<int> v = expected;
    auto res = tt::sync_wait(
        ex::just(v.begin(), v.end(), -2) | hpx::shift_left(policy));
    HPX_TEST(hpx::get<0>(*res) == v.end());
    HPX_TEST(v == expected);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    test_forward_list_shift_left();
    test_negative_shift_left();

    unsigned int seed1 = static_cast<unsigned int>(std::time(nullptr));
    if (vm.count("seed"))
        seed1 = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed1 << std::endl;
    std::srand(seed1);

    seed = seed1;

    shift_left_test();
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

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
