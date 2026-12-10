//  Copyright (c) 2020 Francisco Jose Tapia (fjtapia@gmail.com )
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/iterator_support/tests/iter_sent.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "test_utils.hpp"

////////////////////////////////////////////////////////////////////////////
unsigned int seed = std::random_device{}();
std::mt19937 gen(seed);

#define TEST_SIZE 1007

template <typename IteratorTag>
void test_partial_sort_range_sent(IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;

    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE + 1);
    B.reserve(TEST_SIZE + 1);

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A.emplace_back(i);
    }
    std::shuffle(A.begin(), A.end() - 1, gen);

    for (std::uint64_t i = 1; i < TEST_SIZE; ++i)
    {
        B = A;
        hpx::ranges::partial_sort(B.begin(),
            B.begin() + static_cast<std::ptrdiff_t>(i),
            sentinel<std::uint64_t>{TEST_SIZE}, compare_t());

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_TEST(B[j] == j);
        }
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_partial_sort_range_sent(ExPolicy policy, IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;

    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE + 1);
    B.reserve(TEST_SIZE + 1);

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A.emplace_back(i);
    }
    std::shuffle(A.begin(), A.end() - 1, gen);

    for (std::uint64_t i = 1; i < TEST_SIZE; ++i)
    {
        B = A;
        hpx::ranges::partial_sort(policy, B.begin(),
            B.begin() + static_cast<std::ptrdiff_t>(i),
            sentinel<std::uint64_t>{TEST_SIZE}, compare_t());

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_TEST(B[j] == j);
        }
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_partial_sort_range_async_sent(ExPolicy p, IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;

    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE + 1);
    B.reserve(TEST_SIZE + 1);

    for (std::uint64_t i = 0; i <= TEST_SIZE; ++i)
    {
        A.emplace_back(i);
    }
    std::shuffle(A.begin(), A.end() - 1, gen);

    for (std::uint64_t i = 1; i < TEST_SIZE; ++i)
    {
        B = A;
        auto result = hpx::ranges::partial_sort(p, B.begin(),
            B.begin() + static_cast<std::ptrdiff_t>(i),
            sentinel<std::uint64_t>{TEST_SIZE}, compare_t());
        result.wait();

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_TEST(B[j] == j);
        }
    }
}

template <typename IteratorTag>
void test_partial_sort_range(IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;

    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE);
    B.reserve(TEST_SIZE);

    for (std::uint64_t i = 0; i < TEST_SIZE; ++i)
    {
        A.emplace_back(i);
    }
    std::shuffle(A.begin(), A.end(), gen);

    for (std::uint64_t i = 1; i < TEST_SIZE; ++i)
    {
        B = A;
        hpx::ranges::partial_sort(
            B, B.begin() + static_cast<std::ptrdiff_t>(i), compare_t());

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_TEST(B[j] == j);
        }
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_partial_sort_range(ExPolicy policy, IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;

    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE);
    B.reserve(TEST_SIZE);

    for (std::uint64_t i = 0; i < TEST_SIZE; ++i)
    {
        A.emplace_back(i);
    }
    std::shuffle(A.begin(), A.end(), gen);

    for (std::uint64_t i = 1; i < TEST_SIZE; ++i)
    {
        B = A;
        hpx::ranges::partial_sort(
            policy, B, B.begin() + static_cast<std::ptrdiff_t>(i), compare_t());

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_TEST(B[j] == j);
        }
    }
}

template <typename ExPolicy, typename IteratorTag>
void test_partial_sort_range_async(ExPolicy p, IteratorTag)
{
    using compare_t = std::less<std::uint64_t>;

    std::vector<std::uint64_t> A, B;
    A.reserve(TEST_SIZE);
    B.reserve(TEST_SIZE);

    for (std::uint64_t i = 0; i < TEST_SIZE; ++i)
    {
        A.emplace_back(i);
    }
    std::shuffle(A.begin(), A.end(), gen);

    for (std::uint64_t i = 1; i < TEST_SIZE; ++i)
    {
        B = A;
        auto result = hpx::ranges::partial_sort(
            p, B, B.begin() + static_cast<std::ptrdiff_t>(i), compare_t());
        result.wait();

        for (std::uint64_t j = 0; j < i; ++j)
        {
            HPX_TEST(B[j] == j);
        }
    }
}

// A task policy with a projection that holds data (a member pointer): the
// returned future must not depend on the comparator and the projection
// passed in, which are gone when it is waited for. The range is large
// enough for the parallel partial sort to spawn tasks.
struct record
{
    std::uint64_t key;
    std::uint64_t payload;
};

template <typename ExPolicy>
void test_partial_sort_range_async_projection(ExPolicy p)
{
    std::size_t const size = 100000;
    std::vector<record> A(size);
    for (std::size_t i = 0; i != size; ++i)
    {
        A[i] = record{static_cast<std::uint64_t>(gen() % 1000),
            static_cast<std::uint64_t>(i)};
    }

    std::size_t const middle = size / 2;
    auto const middle_offset = static_cast<std::ptrdiff_t>(middle);

    auto check_prefix = [&](std::vector<record> const& B) {
        std::vector<record> expected = A;
        std::partial_sort(expected.begin(), expected.begin() + middle_offset,
            expected.end(),
            [](record const& a, record const& b) { return a.key < b.key; });
        bool ok = true;
        for (std::size_t j = 0; j != middle; ++j)
        {
            ok = ok && B[j].key == expected[j].key;
        }
        std::vector<std::uint64_t> payloads(size);
        for (std::size_t i = 0; i != size; ++i)
        {
            payloads[i] = B[i].payload;
        }
        std::sort(payloads.begin(), payloads.end());
        for (std::size_t i = 0; i != size; ++i)
        {
            ok = ok && payloads[i] == i;
        }
        HPX_TEST(ok);
    };

    {
        std::vector<record> B = A;
        auto result = hpx::ranges::partial_sort(p, B.begin(),
            B.begin() + middle_offset, B.end(), std::less<>(), &record::key);
        result.get();
        check_prefix(B);
    }
    {
        std::vector<record> B = A;
        auto result = hpx::ranges::partial_sort(
            p, B, B.begin() + middle_offset, std::less<>(), &record::key);
        result.get();
        check_prefix(B);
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

    test_partial_sort_range_async_projection(
        hpx::execution::par(hpx::execution::task));
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("seed"))
        seed = vm["seed"].as<unsigned int>();

    std::cout << "using seed: " << seed << std::endl;
    gen.seed(seed);

    partial_sort_range_test();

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
