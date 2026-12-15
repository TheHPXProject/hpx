//  Copyright (c) 2026 Mohammad Izaan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iostream>
#include <iterator>
#include <numeric>
#include <string>
#include <type_traits>
#include <vector>

#include "../algorithms/test_utils.hpp"

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy, typename IteratorTag, typename T>
void test_exclusive_scan(ExPolicy&& policy, IteratorTag, T)
{
    using base_iterator = typename std::vector<T>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    for (std::size_t size : {0, 1, 2, 17, 64, 1000, 10007})
    {
        std::vector<T> c(size);
        std::iota(std::begin(c), std::end(c), T(1));

        T const init(10);
        auto op = [](T a, T b) { return a + b; };

        // Test with custom op
        std::vector<T> expected(size);
        hpx::exclusive_scan(hpx::execution::seq, std::begin(c), std::end(c),
            std::begin(expected), init, op);

        std::vector<T> actual(size);
        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            auto f = hpx::exclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual), init, op);
            f.wait();
        }
        else
        {
            hpx::exclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual), init, op);
        }

        HPX_TEST(std::equal(
            std::begin(actual), std::end(actual), std::begin(expected)));

        // Test with default op (std::plus<>)
        std::vector<T> expected_def(size);
        hpx::exclusive_scan(hpx::execution::seq, std::begin(c), std::end(c),
            std::begin(expected_def), init);

        std::vector<T> actual_def(size);
        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            auto f = hpx::exclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual_def), init);
            f.wait();
        }
        else
        {
            hpx::exclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual_def), init);
        }

        HPX_TEST(std::equal(std::begin(actual_def), std::end(actual_def),
            std::begin(expected_def)));
    }
}

template <typename ExPolicy, typename IteratorTag, typename T>
void test_inclusive_scan(ExPolicy&& policy, IteratorTag, T)
{
    using base_iterator = typename std::vector<T>::iterator;
    using iterator = test::test_iterator<base_iterator, IteratorTag>;

    for (std::size_t size : {0, 1, 2, 17, 64, 1000, 10007})
    {
        std::vector<T> c(size);
        std::iota(std::begin(c), std::end(c), T(1));

        auto op = [](T a, T b) { return a + b; };
        T const init(10);

        // 3-arg overload: (policy, first, last, dest)
        std::vector<T> expected1(size);
        hpx::inclusive_scan(hpx::execution::seq, std::begin(c), std::end(c),
            std::begin(expected1));

        std::vector<T> actual1(size);
        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            auto f = hpx::inclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual1));
            f.wait();
        }
        else
        {
            hpx::inclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual1));
        }

        HPX_TEST(std::equal(
            std::begin(actual1), std::end(actual1), std::begin(expected1)));

        // 4-arg overload: (policy, first, last, dest, op)
        std::vector<T> expected2(size);
        hpx::inclusive_scan(hpx::execution::seq, std::begin(c), std::end(c),
            std::begin(expected2), op);

        std::vector<T> actual2(size);
        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            auto f = hpx::inclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual2), op);
            f.wait();
        }
        else
        {
            hpx::inclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual2), op);
        }

        HPX_TEST(std::equal(
            std::begin(actual2), std::end(actual2), std::begin(expected2)));

        // 5-arg overload: (policy, first, last, dest, op, init)
        std::vector<T> expected3(size);
        hpx::inclusive_scan(hpx::execution::seq, std::begin(c), std::end(c),
            std::begin(expected3), op, init);

        std::vector<T> actual3(size);
        if constexpr (hpx::is_async_execution_policy_v<std::decay_t<ExPolicy>>)
        {
            auto f = hpx::inclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual3), op, init);
            f.wait();
        }
        else
        {
            hpx::inclusive_scan(policy, iterator(std::begin(c)),
                iterator(std::end(c)), std::begin(actual3), op, init);
        }

        HPX_TEST(std::equal(
            std::begin(actual3), std::end(actual3), std::begin(expected3)));
    }
}

///////////////////////////////////////////////////////////////////////////////
template <typename IteratorTag>
void test_scans()
{
    using namespace hpx::execution;

    test_exclusive_scan(simd, IteratorTag(), int());
    test_exclusive_scan(par_simd, IteratorTag(), int());
    test_exclusive_scan(simd(task), IteratorTag(), int());
    test_exclusive_scan(par_simd(task), IteratorTag(), int());

    test_exclusive_scan(simd, IteratorTag(), double());
    test_exclusive_scan(par_simd, IteratorTag(), double());
    test_exclusive_scan(simd(task), IteratorTag(), double());
    test_exclusive_scan(par_simd(task), IteratorTag(), double());

    test_inclusive_scan(simd, IteratorTag(), int());
    test_inclusive_scan(par_simd, IteratorTag(), int());
    test_inclusive_scan(simd(task), IteratorTag(), int());
    test_inclusive_scan(par_simd(task), IteratorTag(), int());

    test_inclusive_scan(simd, IteratorTag(), double());
    test_inclusive_scan(par_simd, IteratorTag(), double());
    test_inclusive_scan(simd(task), IteratorTag(), double());
    test_inclusive_scan(par_simd(task), IteratorTag(), double());
}

void scan_test()
{
    test_scans<std::random_access_iterator_tag>();
    test_scans<std::forward_iterator_tag>();
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main(hpx::program_options::variables_map&)
{
    scan_test();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
