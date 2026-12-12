//  Copyright (c) 2018 Christopher Ogle
//  Copyright (c) 2020-2025 Hartmut Kaiser
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/iterator_support/tests/iter_sent.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <forward_list>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>

#include "test_utils.hpp"

#define ARR_SIZE 100007

unsigned int seed;

template <typename IteratorTag>
void test_shift_right_sent(IteratorTag)
{
    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    hpx::ranges::shift_right(
        std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, 0);
    HPX_TEST(std::equal(std::begin(c), std::end(c) - 1, std::begin(d)));

    // shift by a negative number should have no effect
    hpx::ranges::shift_right(
        std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, -4);
    HPX_TEST(std::equal(std::begin(c), std::end(c) - 1, std::begin(d)));

    std::size_t n = (std::rand() % (std::size_t) ARR_SIZE) + 1;
    hpx::ranges::shift_right(
        std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, n);

    std::move_backward(std::begin(d),
        std::end(d) - static_cast<std::ptrdiff_t>(n + 1), std::end(d) - 1);

    // verify values
    HPX_TEST(std::equal(std::begin(c) + static_cast<std::ptrdiff_t>(n),
        std::end(c) - 1, std::begin(d) + static_cast<std::ptrdiff_t>(n)));

    // ensure shift by more than n does not crash
    hpx::ranges::shift_right(std::begin(c),
        sentinel<std::size_t>{*std::rbegin(c)}, (std::size_t) (ARR_SIZE + 1));
}

template <typename ExPolicy, typename IteratorTag>
void test_shift_right_sent(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    hpx::ranges::shift_right(
        policy, std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, 0);
    HPX_TEST(std::equal(std::begin(c), std::end(c) - 1, std::begin(d)));

    // shift by a negative number should have no effect
    hpx::ranges::shift_right(
        policy, std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, -4);
    HPX_TEST(std::equal(std::begin(c), std::end(c) - 1, std::begin(d)));

    std::size_t n = (std::rand() % (std::size_t) ARR_SIZE) + 1;
    hpx::ranges::shift_right(
        policy, std::begin(c), sentinel<std::size_t>{*std::rbegin(c)}, n);

    std::move_backward(std::begin(d),
        std::end(d) - static_cast<std::ptrdiff_t>(n + 1), std::end(d) - 1);

    // verify values
    HPX_TEST(std::equal(std::begin(c) + static_cast<std::ptrdiff_t>(n),
        std::end(c) - 1, std::begin(d) + n));

    // ensure shift by more than n does not crash
    hpx::ranges::shift_right(policy, std::begin(c),
        sentinel<std::size_t>{*std::rbegin(c)}, (std::size_t) (ARR_SIZE + 1));
}

template <typename IteratorTag>
void test_shift_right(IteratorTag)
{
    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    hpx::ranges::shift_right(c, 0);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    // shift by a negative number should have no effect
    hpx::ranges::shift_right(c, -4);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    std::size_t n = (std::rand() % (std::size_t) ARR_SIZE) + 1;
    hpx::ranges::shift_right(c, n);

    std::move_backward(std::begin(d),
        std::end(d) - static_cast<std::ptrdiff_t>(n), std::end(d));

    // verify values
    HPX_TEST(std::equal(std::begin(c) + static_cast<std::ptrdiff_t>(n),
        std::end(c), std::begin(d) + static_cast<std::ptrdiff_t>(n)));

    // ensure shift by more than n does not crash
    hpx::ranges::shift_right(c, (std::size_t) (ARR_SIZE + 1));
}

template <typename ExPolicy, typename IteratorTag>
void test_shift_right(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    hpx::ranges::shift_right(policy, c, 0);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    // shift by a negative number should have no effect
    hpx::ranges::shift_right(policy, c, -4);
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    std::size_t n = (std::rand() % (std::size_t) ARR_SIZE) + 1;
    hpx::ranges::shift_right(policy, c, n);

    std::move_backward(std::begin(d),
        std::end(d) - static_cast<std::ptrdiff_t>(n), std::end(d));

    // verify values
    HPX_TEST(std::equal(std::begin(c) + static_cast<std::ptrdiff_t>(n),
        std::end(c), std::begin(d) + static_cast<std::ptrdiff_t>(n)));

    // ensure shift by more than n does not crash
    hpx::ranges::shift_right(policy, c, (std::size_t) (ARR_SIZE + 1));
}

template <typename ExPolicy, typename IteratorTag>
void test_shift_right_async(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(ARR_SIZE);
    std::iota(std::begin(c), std::end(c), std::rand());
    std::vector<std::size_t> d = c;

    // shift by zero should have no effect
    auto fut1 = hpx::ranges::shift_right(policy, c, 0);
    fut1.wait();
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    // shift by a negative number should have no effect
    auto fut2 = hpx::ranges::shift_right(policy, c, -4);
    fut2.wait();
    HPX_TEST(std::equal(std::begin(c), std::end(c), std::begin(d)));

    std::size_t n = (std::rand() % (std::size_t) ARR_SIZE) + 1;
    auto fut3 = hpx::ranges::shift_right(policy, c, n);
    fut3.wait();

    std::move_backward(std::begin(d),
        std::end(d) - static_cast<std::ptrdiff_t>(n), std::end(d));

    // verify values
    HPX_TEST(std::equal(std::begin(c) + static_cast<std::ptrdiff_t>(n),
        std::end(c), std::begin(d) + static_cast<std::ptrdiff_t>(n)));

    // ensure shift by more than n does not crash
    auto fut4 =
        hpx::ranges::shift_right(policy, c, (std::size_t) (ARR_SIZE + 1));
    fut4.wait();
}

template <typename IteratorTag>
void test_shift_right()
{
    using namespace hpx::execution;

    test_shift_right(IteratorTag());
    test_shift_right(seq, IteratorTag());
    test_shift_right(par, IteratorTag());
    test_shift_right(par_unseq, IteratorTag());

    test_shift_right_async(seq(task), IteratorTag());
    test_shift_right_async(par(task), IteratorTag());

    test_shift_right_sent(IteratorTag());
    test_shift_right_sent(seq, IteratorTag());
    test_shift_right_sent(par, IteratorTag());
    test_shift_right_sent(par_unseq, IteratorTag());
}

void shift_right_test()
{
    test_shift_right<std::random_access_iterator_tag>();
    test_shift_right<std::forward_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////
void test_forward_list_shifts()
{
    auto test = [](auto policy) {
        for (int const n : {0, 1, 4, 5})
        {
            std::forward_list<int> left{1, 2, 3, 4};
            std::forward_list<int> right = left;
            auto left_result = hpx::ranges::shift_left(policy, left, n);
            auto right_result =
                hpx::ranges::shift_right(policy, right.begin(), right.end(), n);
            auto const left_end = [&] {
                if constexpr (hpx::is_async_execution_policy_v<
                                  decltype(policy)>)
                    return left_result.get();
                else
                    return left_result;
            }();
            auto const right_begin = [&] {
                if constexpr (hpx::is_async_execution_policy_v<
                                  decltype(policy)>)
                    return right_result.get();
                else
                    return right_result;
            }();

            HPX_TEST_EQ(
                std::distance(left.begin(), left_end), n < 4 ? 4 - n : 0);
            HPX_TEST_EQ(
                std::distance(right.begin(), right_begin), (std::min) (n, 4));
            if (n == 1)
            {
                HPX_TEST((std::vector<int>(left.begin(), left_end) ==
                    std::vector<int>{2, 3, 4}));
                HPX_TEST((std::vector<int>(right_begin, right.end()) ==
                    std::vector<int>{1, 2, 3}));
            }
            else
            {
                HPX_TEST(left == (std::forward_list<int>{1, 2, 3, 4}));
                HPX_TEST(right == (std::forward_list<int>{1, 2, 3, 4}));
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
    std::forward_list<int> right = left;
    auto left_result = tt::sync_wait(
        ex::just(left.begin(), left.end(), 1) | hpx::shift_left(policy));
    auto right_result = tt::sync_wait(
        ex::just(right.begin(), right.end(), 1) | hpx::shift_right(policy));
    HPX_TEST((std::vector<int>(left.begin(), hpx::get<0>(*left_result)) ==
        std::vector<int>{2, 3, 4}));
    HPX_TEST((std::vector<int>(hpx::get<0>(*right_result), right.end()) ==
        std::vector<int>{1, 2, 3}));
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed1 = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed1 = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed1 << std::endl;
    std::srand(seed1);

    seed = seed1;

    shift_right_test();
    test_forward_list_shifts();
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
