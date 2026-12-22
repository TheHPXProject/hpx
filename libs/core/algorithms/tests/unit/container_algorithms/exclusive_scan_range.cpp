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
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iostream>
#include <iterator>
#include <random>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

#include "test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
unsigned int seed;
std::mt19937 gen;
std::uniform_int_distribution<> dis(1, 10006);

template <typename IteratorTag>
void test_exclusive_scan_sent(IteratorTag)
{
    auto end_len = dis(gen);
    std::vector<std::size_t> c(10007);
    std::vector<std::size_t> d(end_len);
    std::fill(std::begin(c), std::begin(c) + end_len, std::size_t(1));
    c[end_len] = 2;

    std::size_t const val(0);
    auto op = [](std::size_t v1, std::size_t v2) { return v1 + v2; };

    auto res = hpx::ranges::exclusive_scan(
        std::begin(c), sentinel<std::size_t>{2}, std::begin(d), val, op);

    HPX_TEST(res.in == std::begin(c) + end_len);
    HPX_TEST(res.out == std::begin(d) + end_len);

    // verify values
    std::vector<std::size_t> e(end_len);
    hpx::parallel::detail::scalar_exclusive_scan(
        std::begin(c), std::begin(c) + end_len, std::begin(e), val, op);

    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(e)));
}

template <typename ExPolicy, typename IteratorTag>
void test_exclusive_scan_sent(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    auto end_len = dis(gen);
    std::vector<std::size_t> c(10007);
    std::vector<std::size_t> d(end_len);
    std::fill(std::begin(c), std::begin(c) + end_len, std::size_t(1));
    c[end_len] = 2;

    std::size_t const val(0);
    auto op = [](std::size_t v1, std::size_t v2) { return v1 + v2; };

    auto res = hpx::ranges::exclusive_scan(policy, std::begin(c),
        sentinel<std::size_t>{2}, std::begin(d), val, op);

    HPX_TEST(res.in == std::begin(c) + end_len);
    HPX_TEST(res.out == std::begin(d) + end_len);

    // verify values
    std::vector<std::size_t> e(end_len);
    hpx::parallel::detail::scalar_exclusive_scan(
        std::begin(c), std::begin(c) + end_len, std::begin(e), val, op);

    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(e)));
}

template <typename IteratorTag>
void test_exclusive_scan(IteratorTag)
{
    std::vector<std::size_t> c(10007);
    std::vector<std::size_t> d(c.size());
    std::fill(std::begin(c), std::end(c), std::size_t(1));

    std::size_t const val(0);
    auto op = [](std::size_t v1, std::size_t v2) { return v1 + v2; };

    auto res = hpx::ranges::exclusive_scan(c, std::begin(d), val, op);

    HPX_TEST(res.in == std::end(c));
    HPX_TEST(res.out == std::end(d));

    // verify values
    std::vector<std::size_t> e(c.size());
    hpx::parallel::detail::scalar_exclusive_scan(
        std::begin(c), std::end(c), std::begin(e), val, op);

    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(e)));
}

template <typename ExPolicy, typename IteratorTag>
void test_exclusive_scan(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(10007);
    std::vector<std::size_t> d(c.size());
    std::fill(std::begin(c), std::end(c), std::size_t(1));

    std::size_t const val(0);
    auto op = [](std::size_t v1, std::size_t v2) { return v1 + v2; };

    auto res = hpx::ranges::exclusive_scan(policy, c, std::begin(d), val, op);

    HPX_TEST(res.in == std::end(c));
    HPX_TEST(res.out == std::end(d));

    // verify values
    std::vector<std::size_t> e(c.size());
    hpx::parallel::detail::scalar_exclusive_scan(
        std::begin(c), std::end(c), std::begin(e), val, op);

    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(e)));
}

template <typename ExPolicy, typename IteratorTag>
void test_exclusive_scan_async(ExPolicy policy, IteratorTag)
{
    static_assert(hpx::is_execution_policy<ExPolicy>::value,
        "hpx::is_execution_policy<ExPolicy>::value");

    std::vector<std::size_t> c(10007);
    std::vector<std::size_t> d(c.size());
    std::fill(std::begin(c), std::end(c), std::size_t(1));

    std::size_t const val(0);
    auto op = [](std::size_t v1, std::size_t v2) { return v1 + v2; };

    hpx::future<void> fut =
        hpx::ranges::exclusive_scan(policy, c, std::begin(d), val, op);
    fut.wait();

    // verify values
    std::vector<std::size_t> e(c.size());
    hpx::parallel::detail::scalar_exclusive_scan(
        std::begin(c), std::end(c), std::begin(e), val, op);

    HPX_TEST(std::equal(std::begin(d), std::end(d), std::begin(e)));
}

template <typename IteratorTag>
void test_exclusive_scan()
{
    using namespace hpx::execution;

    test_exclusive_scan(IteratorTag());
    test_exclusive_scan(seq, IteratorTag());
    test_exclusive_scan(par, IteratorTag());
    test_exclusive_scan(par_unseq, IteratorTag());

    test_exclusive_scan_async(seq(task), IteratorTag());
    test_exclusive_scan_async(par(task), IteratorTag());

    test_exclusive_scan_sent(IteratorTag());
    test_exclusive_scan_sent(seq, IteratorTag());
    test_exclusive_scan_sent(par, IteratorTag());
    test_exclusive_scan_sent(par_unseq, IteratorTag());
}

// a single-pass input and an output-only iterator: the scans return the
// positions they reached, the input is read once
void test_exclusive_scan_single_pass()
{
    auto const twice = [](int x) { return 2 * x; };

    std::istringstream stream("1 2 3 4 5 6 7 8 9");
    std::vector<int> out;
    auto const result = hpx::ranges::exclusive_scan(
        std::counted_iterator(std::istream_iterator<int>(stream), 3),
        std::default_sentinel, std::back_inserter(out), 0);
    HPX_TEST(out == std::vector<int>({0, 1, 3}));
    HPX_TEST_EQ(result.in.count(), 0);
    int next = 0;
    stream >> next;
    HPX_TEST_EQ(next, 5);    // (the iterator has read 4 ahead)

    std::istringstream transform_stream("1 2 3 4 5 6 7 8 9");
    std::vector<int> transform_out;
    auto const transform_result = hpx::ranges::transform_exclusive_scan(
        std::counted_iterator(std::istream_iterator<int>(transform_stream), 3),
        std::default_sentinel, std::back_inserter(transform_out), 0,
        std::plus<>{}, twice);
    HPX_TEST(transform_out == std::vector<int>({0, 2, 6}));
    HPX_TEST_EQ(transform_result.in.count(), 0);
    transform_stream >> next;
    HPX_TEST_EQ(next, 5);

    // the forms without a policy, sized input, output-only iterator
    int const values[] = {1, 2, 3};
    std::vector<int> d;
    hpx::exclusive_scan(
        std::begin(values), std::end(values), std::back_inserter(d), 0);
    HPX_TEST(d == std::vector<int>({0, 1, 3}));
}

void exclusive_scan_test()
{
    test_exclusive_scan_single_pass();
    test_exclusive_scan<std::random_access_iterator_tag>();
    test_exclusive_scan<std::forward_iterator_tag>();
}

////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map& vm)
{
    unsigned int seed1 = (unsigned int) std::time(nullptr);
    if (vm.count("seed"))
        seed1 = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed1 << std::endl;
    std::srand(seed1);

    seed = seed1;
    gen = std::mt19937(seed);

    exclusive_scan_test();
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
