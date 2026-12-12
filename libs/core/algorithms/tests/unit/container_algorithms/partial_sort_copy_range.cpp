//  Copyright (c) 2020 Francisco Jose Tapia (fjtapia@gmail.com )
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/assert.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/iterator_support/tests/iter_sent.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <list>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

#if defined(HPX_DEBUG)
#define TEST_SIZE 111
#else
#define TEST_SIZE 1007
#endif

template <typename IteratorTag>
void test_partial_sort_range_sent(IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;
    std::list<std::uint64_t> lst;
    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE + 1);
    B.reserve(TEST_SIZE + 1);

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A.emplace_back(i);
        B.emplace_back(i);
    }

    std::shuffle(A.begin(), A.end() - 1, gen);
    lst.insert(lst.end(), A.begin(), A.end());

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A = B;

        hpx::ranges::partial_sort_copy(lst.begin(),
            sentinel<std::uint64_t>{TEST_SIZE}, A.begin(),
            sentinel<std::uint64_t>{
                *(A.begin() + static_cast<std::ptrdiff_t>(i))},
            compare_t());

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_ASSERT(A[j] == j);
        };
    };
}

template <typename ExPolicy, typename IteratorTag>
void test_partial_sort_range_sent(ExPolicy policy, IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;
    std::list<std::uint64_t> lst;
    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE + 1);
    B.reserve(TEST_SIZE + 1);

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A.emplace_back(i);
        B.emplace_back(i);
    }

    std::shuffle(A.begin(), A.end() - 1, gen);
    lst.insert(lst.end(), A.begin(), A.end());

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A = B;

        hpx::ranges::partial_sort_copy(policy, lst.begin(),
            sentinel<std::uint64_t>{TEST_SIZE}, A.begin(),
            sentinel<std::uint64_t>{
                *(A.begin() + static_cast<std::ptrdiff_t>(i))},
            compare_t());

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_ASSERT(A[j] == j);
        };
    };
}

template <typename ExPolicy, typename IteratorTag>
void test_partial_sort_range_async_sent(ExPolicy p, IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;
    std::list<std::uint64_t> lst;
    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE + 1);
    B.reserve(TEST_SIZE + 1);

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A.emplace_back(i);
        B.emplace_back(i);
    }

    std::shuffle(A.begin(), A.end() - 1, gen);
    lst.insert(lst.end(), A.begin(), A.end());

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A = B;

        auto result = hpx::ranges::partial_sort_copy(p, lst.begin(),
            sentinel<std::uint64_t>{TEST_SIZE}, A.begin(),
            sentinel<std::uint64_t>{
                *(A.begin() + static_cast<std::ptrdiff_t>(i))},
            compare_t());
        result.get();

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_ASSERT(A[j] == j);
        }
    }
}

template <typename IteratorTag>
void test_partial_sort_range(IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;
    std::list<std::uint64_t> lst;
    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE);
    B.reserve(TEST_SIZE);

    for (std::uint64_t i = 0; i < TEST_SIZE; ++i)
    {
        A.emplace_back(i);
        B.emplace_back(i);
    }

    std::shuffle(A.begin(), A.end(), gen);
    lst.insert(lst.end(), A.begin(), A.end());

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A = B;

        hpx::ranges::partial_sort_copy(lst, A, compare_t());

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_ASSERT(A[j] == j);
        };
    };
}

template <typename ExPolicy, typename IteratorTag>
void test_partial_sort_range(ExPolicy policy, IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;
    std::list<std::uint64_t> lst;
    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE);
    B.reserve(TEST_SIZE);

    for (std::uint64_t i = 0; i < TEST_SIZE; ++i)
    {
        A.emplace_back(i);
        B.emplace_back(i);
    }

    std::shuffle(A.begin(), A.end(), gen);
    lst.insert(lst.end(), A.begin(), A.end());

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A = B;

        hpx::ranges::partial_sort_copy(policy, lst, A, compare_t());

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_ASSERT(A[j] == j);
        };
    };
}

template <typename ExPolicy, typename IteratorTag>
void test_partial_sort_range_async(ExPolicy p, IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;
    std::list<std::uint64_t> lst;
    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE);
    B.reserve(TEST_SIZE);

    for (std::uint64_t i = 0; i < TEST_SIZE; ++i)
    {
        A.emplace_back(i);
        B.emplace_back(i);
    }

    std::shuffle(A.begin(), A.end(), gen);
    lst.insert(lst.end(), A.begin(), A.end());

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A = B;

        auto result = hpx::ranges::partial_sort_copy(p, lst, A, compare_t());
        result.get();

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_ASSERT(A[j] == j);
        }
    }
}

template <typename IteratorTag>
void test_partial_sort_range()
{
    using namespace hpx::execution;

    test_partial_sort_range(IteratorTag());
    test_partial_sort_range(seq, IteratorTag());
    test_partial_sort_range(par, IteratorTag());
    test_partial_sort_range(par_unseq, IteratorTag());

    test_partial_sort_range_async(seq(task), IteratorTag());
    test_partial_sort_range_async(par(task), IteratorTag());

    test_partial_sort_range_sent(IteratorTag());
    test_partial_sort_range_sent(seq, IteratorTag());
    test_partial_sort_range_sent(par, IteratorTag());
    test_partial_sort_range_sent(par_unseq, IteratorTag());

    test_partial_sort_range_async_sent(seq(task), IteratorTag());
    test_partial_sort_range_async_sent(par(task), IteratorTag());
}

void partial_sort_range_test()
{
    test_partial_sort_range<std::random_access_iterator_tag>();
    test_partial_sort_range<std::forward_iterator_tag>();
}

void test_partial_sort_copy_single_pass()
{
    auto test = [](char const* input, std::vector<int> output,
                    std::vector<int> const& expected, std::ptrdiff_t size) {
        std::istringstream stream(input);
        auto const result =
            hpx::ranges::partial_sort_copy(std::istream_iterator<int>(stream),
                std::default_sentinel, output.begin(), output.end());
        HPX_TEST(result.in == std::default_sentinel);
        HPX_TEST_EQ(result.out - output.begin(), size);
        HPX_TEST(output == expected);
    };

    test("3 1 2", {-1, -1}, {1, 2}, 2);
    test("", {-1, -1}, {-1, -1}, 0);
    test("3 1 2", {}, {}, 0);
    test("3 1 2", {-1, -1, -1, -1}, {1, 2, 3, -1}, 3);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    partial_sort_range_test();
    test_partial_sort_copy_single_pass();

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
