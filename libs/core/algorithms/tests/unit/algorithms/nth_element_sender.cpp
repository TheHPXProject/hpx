//  Copyright (c) 2024 Tobias Wukovitsch
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <iostream>
#include <iterator>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

constexpr std::size_t num_elements{10007};

template <typename LnPolicy, typename ExPolicy, typename IteratorTag>
void test_nth_element_sender(
    LnPolicy ln_policy, ExPolicy&& ex_policy, IteratorTag)
{
    static_assert(hpx::is_async_execution_policy_v<ExPolicy>,
        "hpx::is_async_execution_policy_v<ExPolicy>");

    using base_iterator = std::vector<std::size_t>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;
    using scheduler_t = ex::thread_pool_policy_scheduler<LnPolicy>;

    std::vector<std::size_t> c(num_elements);
    std::generate(std::begin(c), std::end(c),
        []() { return std::rand() % num_elements; });
    std::vector<std::size_t> d = c;

    auto rand_index = std::rand() % num_elements;
    auto const nth = static_cast<std::ptrdiff_t>(rand_index);

    auto exec = ex::explicit_scheduler_executor(scheduler_t(ln_policy));

    tt::sync_wait(ex::just(iterator(std::begin(c)),
                      iterator(std::begin(c) + nth), iterator(std::end(c))) |
        hpx::nth_element(ex_policy.on(exec)));

    std::nth_element(std::begin(d), std::begin(d) + nth, std::end(d));

    HPX_TEST(*(std::begin(c) + nth) == *(std::begin(d) + nth));

    for (size_t k = 0; k < rand_index; k++)
    {
        HPX_TEST(c[k] <= c[rand_index]);
    }

    for (size_t k = rand_index + 1; k < num_elements; k++)
    {
        HPX_TEST(c[k] >= c[rand_index]);
    }
}

template <typename IteratorTag>
void nth_element_sender_test()
{
    using namespace hpx::execution;
    test_nth_element_sender(hpx::launch::sync, seq(task), IteratorTag());
    test_nth_element_sender(hpx::launch::sync, unseq(task), IteratorTag());

    test_nth_element_sender(hpx::launch::async, par(task), IteratorTag());
    test_nth_element_sender(hpx::launch::async, par_unseq(task), IteratorTag());
}

////////////////////////////////////////////////////////////////////////////
// Small ranges, where the partitioning narrows down to a range of one
// element. With a parallel policy on a scheduler executor this runs the loop
// inside ex::then. The range is followed by a guard element with the same key
// as the largest element of the range: nth_element must neither compare it
// nor move it (an element with an equal key is the one that would be swapped
// in).
struct keyed_value
{
    int key;
    int id;
};

constexpr int guard_id = -1;

template <typename LnPolicy, typename ExPolicy, typename IteratorTag>
void test_nth_element_sender_small_range(LnPolicy ln_policy,
    ExPolicy&& ex_policy, IteratorTag, char const* name,
    std::vector<int> const& keys, std::size_t const nth_index)
{
    static_assert(hpx::is_async_execution_policy_v<ExPolicy>,
        "hpx::is_async_execution_policy_v<ExPolicy>");

    using base_iterator = std::vector<keyed_value>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;
    using scheduler_t = ex::thread_pool_policy_scheduler<LnPolicy>;

    std::vector<keyed_value> buf;
    for (std::size_t i = 0; i != keys.size(); ++i)
    {
        buf.push_back({keys[i], static_cast<int>(i)});
    }
    int const guard_key = *std::max_element(keys.begin(), keys.end());
    buf.push_back({guard_key, guard_id});

    std::atomic<int> guard_compared(0);
    auto comp = [&](keyed_value const& a, keyed_value const& b) {
        if (a.id == guard_id || b.id == guard_id)
        {
            ++guard_compared;
        }
        return a.key < b.key;
    };

    auto const first = buf.begin();
    auto const last = buf.begin() + static_cast<std::ptrdiff_t>(keys.size());
    auto const nth = first + static_cast<std::ptrdiff_t>(nth_index);

    auto exec = ex::explicit_scheduler_executor(scheduler_t(ln_policy));

    tt::sync_wait(
        ex::just(iterator(first), iterator(nth), iterator(last), comp) |
        hpx::nth_element(ex_policy.on(exec)));

    // the guard is neither compared, nor moved into the range
    HPX_TEST_EQ_MSG(guard_compared.load(), 0, name);
    HPX_TEST_EQ_MSG(last->id, guard_id, name);
    HPX_TEST_EQ_MSG(last->key, guard_key, name);
    for (auto it = first; it != last; ++it)
    {
        HPX_TEST_NEQ_MSG(it->id, guard_id, name);
    }

    // the nth element is the one std::nth_element finds, and the range is
    // partitioned around it
    std::vector<int> expected(keys);
    std::nth_element(expected.begin(),
        expected.begin() + static_cast<std::ptrdiff_t>(nth_index),
        expected.end());
    HPX_TEST_EQ_MSG(nth->key, expected[nth_index], name);
    for (auto it = first; it != nth; ++it)
    {
        HPX_TEST_LTE_MSG(it->key, nth->key, name);
    }
    for (auto it = nth + 1; it != last; ++it)
    {
        HPX_TEST_LTE_MSG(nth->key, it->key, name);
    }
}

template <typename LnPolicy, typename ExPolicy, typename IteratorTag>
void test_nth_element_sender_small_ranges(
    LnPolicy ln_policy, ExPolicy&& ex_policy, IteratorTag)
{
    std::vector<int> ascending(100);
    std::iota(ascending.begin(), ascending.end(), 0);

    test_nth_element_sender_small_range(
        ln_policy, ex_policy, IteratorTag(), "one element", {42}, 0);
    test_nth_element_sender_small_range(ln_policy, ex_policy, IteratorTag(),
        "sorted three elements, nth = last - 1", {1, 2, 3}, 2);
    test_nth_element_sender_small_range(ln_policy, ex_policy, IteratorTag(),
        "sorted range, nth = last - 1", ascending, ascending.size() - 1);
}

template <typename IteratorTag>
void nth_element_sender_small_range_test()
{
    using namespace hpx::execution;
    test_nth_element_sender_small_ranges(
        hpx::launch::sync, seq(task), IteratorTag());
    test_nth_element_sender_small_ranges(
        hpx::launch::sync, unseq(task), IteratorTag());

    test_nth_element_sender_small_ranges(
        hpx::launch::async, par(task), IteratorTag());
    test_nth_element_sender_small_ranges(
        hpx::launch::async, par_unseq(task), IteratorTag());
}

////////////////////////////////////////////////////////////////////////////
// hpx::ranges::nth_element returns the end of the input range, also if the
// partitioning narrows the range down from its end (nth close to first).
template <typename LnPolicy, typename ExPolicy, typename IteratorTag>
void test_nth_element_sender_result(LnPolicy ln_policy, ExPolicy&& ex_policy,
    IteratorTag, std::size_t const size, std::size_t const nth_index)
{
    static_assert(hpx::is_async_execution_policy_v<ExPolicy>,
        "hpx::is_async_execution_policy_v<ExPolicy>");

    using base_iterator = std::vector<int>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;
    using scheduler_t = ex::thread_pool_policy_scheduler<LnPolicy>;

    // all values are different, the nth smallest one is nth_index
    std::vector<int> c(size);
    std::iota(c.begin(), c.end(), 0);
    std::shuffle(c.begin(), c.end(), gen);

    auto const nth = c.begin() + static_cast<std::ptrdiff_t>(nth_index);

    auto exec = ex::explicit_scheduler_executor(scheduler_t(ln_policy));

    auto result = tt::sync_wait(
        ex::just(iterator(c.begin()), iterator(nth), iterator(c.end())) |
        hpx::ranges::nth_element(ex_policy.on(exec)));

    HPX_TEST(result.has_value());
    if (result)
    {
        // compare the distance from the start, that shows how far off it is
        HPX_TEST_EQ(hpx::get<0>(*result).base() - c.begin(),
            static_cast<std::ptrdiff_t>(size));
    }

    if (nth_index != size)
    {
        HPX_TEST_EQ(*nth, static_cast<int>(nth_index));
    }
}

template <typename LnPolicy, typename ExPolicy, typename IteratorTag>
void test_nth_element_sender_results(
    LnPolicy ln_policy, ExPolicy&& ex_policy, IteratorTag)
{
    for (std::size_t const size : {0, 1, 2, 3, 100, 10007})
    {
        // the last one is nth == last, where nothing is partitioned
        for (std::size_t const nth_index :
            {std::size_t(0), size / 4, size / 2, size - size / 4, size})
        {
            test_nth_element_sender_result(
                ln_policy, ex_policy, IteratorTag(), size, nth_index);
        }
    }
}

template <typename IteratorTag>
void nth_element_sender_result_test()
{
    using namespace hpx::execution;
    test_nth_element_sender_results(
        hpx::launch::sync, seq(task), IteratorTag());
    test_nth_element_sender_results(
        hpx::launch::sync, unseq(task), IteratorTag());

    test_nth_element_sender_results(
        hpx::launch::async, par(task), IteratorTag());
    test_nth_element_sender_results(
        hpx::launch::async, par_unseq(task), IteratorTag());
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    std::srand(seed);
    gen.seed(seed);

    nth_element_sender_test<std::random_access_iterator_tag>();
    nth_element_sender_small_range_test<std::random_access_iterator_tag>();
    nth_element_sender_result_test<std::random_access_iterator_tag>();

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
