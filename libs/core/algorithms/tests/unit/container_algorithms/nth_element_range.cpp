//  Copyright (c) 2018 Christopher Ogle
//  Copyright (c) 2020 Hartmut Kaiser
//  Copyright (c) 2020 Francisco Jose Tapia (fjtapia@gmail.com)
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/iterator_support/tests/iter_sent.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <string>
#include <unordered_set>
#include <vector>

#include "test_utils.hpp"

struct S
{
    std::size_t val;
};

////////////////////////////////////////////////////////////////////////////
#define TEST_SIZE 10007

unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

template <typename IteratorTag>
void test_nth_element_sent(IteratorTag)
{
    using base_iterator = std::vector<std::size_t>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;
    using sentinel = test::sentinel_from_iterator<iterator>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::iota(c.begin(), c.end(), 1);
    std::shuffle(c.begin(), c.end(), gen);
    std::vector<std::size_t> d = c;

    // nth inside the range, which ends before the last element
    auto rand_index = std::rand() % (TEST_SIZE - 1);

    auto result = hpx::ranges::nth_element(iterator(std::begin(c)),
        iterator(std::begin(c) + rand_index),
        sentinel(iterator(std::end(c) - 1)));

    HPX_TEST(result == iterator(std::end(c) - 1));

    std::nth_element(
        std::begin(d), std::begin(d) + rand_index, std::end(d) - 1);

    HPX_TEST(*(std::begin(c) + rand_index) == *(std::begin(d) + rand_index));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (int k = rand_index + 1; k < TEST_SIZE - 1; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_nth_element_sent(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    using base_iterator = std::vector<std::size_t>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;
    using sentinel = test::sentinel_from_iterator<iterator>;

    std::vector<std::size_t> c(TEST_SIZE);
    std::iota(c.begin(), c.end(), 1);
    std::shuffle(c.begin(), c.end(), gen);
    std::vector<std::size_t> d = c;

    // nth inside the range, which ends before the last element
    auto rand_index = std::rand() % (TEST_SIZE - 1);

    auto result = hpx::ranges::nth_element(policy, iterator(std::begin(c)),
        iterator(std::begin(c) + rand_index),
        sentinel(iterator(std::end(c) - 1)));

    HPX_TEST(result == iterator(std::end(c) - 1));

    std::nth_element(
        std::begin(d), std::begin(d) + rand_index, std::end(d) - 1);

    HPX_TEST(*(std::begin(c) + rand_index) == *(std::begin(d) + rand_index));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (int k = rand_index + 1; k < TEST_SIZE - 1; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename IteratorTag>
void test_nth_element(IteratorTag)
{
    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });
    std::vector<std::size_t> d = c;

    auto rand_index = std::rand() % TEST_SIZE;

    auto result = hpx::ranges::nth_element(c, std::begin(c) + rand_index);
    HPX_TEST(result == std::end(c));

    std::nth_element(std::begin(d), std::begin(d) + rand_index, std::end(d));

    HPX_TEST(*(std::begin(c) + rand_index) == *(std::begin(d) + rand_index));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (int k = rand_index + 1; k < TEST_SIZE; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_nth_element(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });
    std::vector<std::size_t> d = c;

    auto rand_index = std::rand() % TEST_SIZE;

    auto result =
        hpx::ranges::nth_element(policy, c, std::begin(c) + rand_index);
    HPX_TEST(result == std::end(c));

    std::nth_element(std::begin(d), std::begin(d) + rand_index, std::end(d));

    HPX_TEST(*(std::begin(c) + rand_index) == *(std::begin(d) + rand_index));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (int k = rand_index + 1; k < TEST_SIZE; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_nth_element_async(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(TEST_SIZE);
    std::generate(
        std::begin(c), std::end(c), []() { return std::rand() % TEST_SIZE; });
    std::vector<std::size_t> d = c;

    auto rand_index = std::rand() % TEST_SIZE;

    auto result =
        hpx::ranges::nth_element(policy, c, std::begin(c) + rand_index);
    result.wait();

    HPX_TEST(result.get() == std::end(c));

    std::nth_element(std::begin(d), std::begin(d) + rand_index, std::end(d));

    HPX_TEST(*(std::begin(c) + rand_index) == *(std::begin(d) + rand_index));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (int k = rand_index + 1; k < TEST_SIZE; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename ExPolicy>
void test_nth_element_projection(ExPolicy policy)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<S> c(TEST_SIZE);
    for (std::size_t i = 0; i < TEST_SIZE; ++i)
        c[i].val = TEST_SIZE - i;

    auto rand_index = std::rand() % TEST_SIZE;
    auto nth = std::begin(c) + rand_index;

    hpx::ranges::nth_element(policy, c, nth, std::less<std::size_t>{}, &S::val);

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k].val <= c[rand_index].val);
    }

    for (int k = rand_index + 1; k < TEST_SIZE; k++)
    {
        HPX_TEST(c[k].val >= c[rand_index].val);
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_nth_element_sent_projection(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    using base_iterator = std::vector<S>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;
    using sentinel = test::sentinel_from_iterator<iterator>;

    std::vector<S> c(TEST_SIZE);
    for (std::size_t i = 0; i < TEST_SIZE; ++i)
        c[i].val = TEST_SIZE - i;

    // nth inside the range, which ends before the last element
    auto rand_index = std::rand() % (TEST_SIZE - 1);

    auto result = hpx::ranges::nth_element(policy, iterator(std::begin(c)),
        iterator(std::begin(c) + rand_index),
        sentinel(iterator(std::end(c) - 1)), std::less<std::size_t>{}, &S::val);

    HPX_TEST(result == iterator(std::end(c) - 1));

    for (int k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k].val <= c[rand_index].val);
    }

    for (int k = rand_index + 1; k < TEST_SIZE - 1; k++)
    {
        HPX_TEST(c[k].val >= c[rand_index].val);
    }
}

template <typename IteratorTag>
void test_nth_element()
{
    using namespace hpx::execution;

    test_nth_element(IteratorTag());
    test_nth_element(seq, IteratorTag());
    test_nth_element(par, IteratorTag());
    test_nth_element(par_unseq, IteratorTag());

    test_nth_element_async(seq(task), IteratorTag());
    test_nth_element_async(par(task), IteratorTag());

    test_nth_element_sent(IteratorTag());
    test_nth_element_sent(seq, IteratorTag());
    test_nth_element_sent(par, IteratorTag());
    test_nth_element_sent(par_unseq, IteratorTag());

    test_nth_element_projection(seq);
    test_nth_element_projection(par);
    test_nth_element_projection(par_unseq);

    test_nth_element_sent_projection(seq, IteratorTag());
    test_nth_element_sent_projection(par, IteratorTag());
    test_nth_element_sent_projection(par_unseq, IteratorTag());
}

void nth_element_test()
{
    test_nth_element<std::random_access_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////
// With par(task), the partitioning runs on the policy's executor: the future
// is returned before it is done, and it holds the end of the range. The
// comparator waits until the future was returned, so a partitioning that ran
// on the calling thread would wait for the deadline and fail the test.
template <typename Call>
void test_nth_element_task_returns_early(Call call)
{
    std::vector<std::size_t> c(10007);
    std::iota(std::begin(c), std::end(c), std::size_t(0));
    std::shuffle(std::begin(c), std::end(c), gen);

    std::atomic<bool> returned(false);
    std::atomic<bool> timed_out(false);
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    auto comp = [&](std::size_t a, std::size_t b) {
        while (!returned.load(std::memory_order_acquire))
        {
            if (std::chrono::steady_clock::now() > deadline)
            {
                timed_out = true;
                break;
            }
            hpx::this_thread::yield();
        }
        return a < b;
    };

    std::size_t const nth = c.size() / 3;
    auto f = call(c, std::begin(c) + static_cast<std::ptrdiff_t>(nth), comp);
    returned.store(true, std::memory_order_release);
    auto const result = f.get();

    HPX_TEST(!timed_out.load());
    HPX_TEST(result == std::end(c));
    HPX_TEST_EQ(c[nth], nth);
}

void nth_element_task_returns_early_test()
{
    using namespace hpx::execution;
    test_nth_element_task_returns_early([](auto& c, auto nth, auto comp) {
        return hpx::ranges::nth_element(
            par(task), std::begin(c), nth, std::end(c), comp);
    });
    test_nth_element_task_returns_early([](auto& c, auto nth, auto comp) {
        return hpx::ranges::nth_element(par(task), c, nth, comp);
    });
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);
    gen.seed(seed);

    nth_element_test();
    nth_element_task_returns_early_test();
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
