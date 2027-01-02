//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// #8886: the chunk functions of the algorithms became named function objects.
// Uses the lambdas took have to keep working: a value that is an array
// (hpx::find and hpx::find_last with a string literal; the lambda copied the
// array) or a function (stored as a pointer), and hpx::ranges::find_first_of
// with a needle whose end is a sentinel of another type than its iterator.

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <iterator>
#include <string>
#include <vector>

template <typename ExPolicy>
void test_array_value(ExPolicy&& policy)
{
    std::vector<std::string> const v = {"x", "abc", "y", "abc", "z"};

    auto const first = hpx::find(policy, v.begin(), v.end(), "abc");
    HPX_TEST(first == std::next(v.begin(), 1));

    auto const last = hpx::find_last(policy, v.begin(), v.end(), "abc");
    HPX_TEST(last == std::next(v.begin(), 3));

    auto const none = hpx::find(policy, v.begin(), v.end(), "none");
    HPX_TEST(none == v.end());
}

// different bodies: linkers may fold identical functions into one address
// (MSVC /OPT:ICF), and the test needs two distinct values
int calls_a = 0;
int calls_b = 0;

void function_a()
{
    ++calls_a;
}

void function_b()
{
    ++calls_b;
}

template <typename ExPolicy>
void test_function_value(ExPolicy&& policy)
{
    std::vector<void (*)()> const v = {
        function_a, function_b, function_a, function_b};

    // the value is a function, T is deduced as a function type
    auto const first = hpx::find(policy, v.begin(), v.end(), function_b);
    HPX_TEST(first == std::next(v.begin(), 1));

    auto const last = hpx::find_last(policy, v.begin(), v.end(), function_a);
    HPX_TEST(last == std::next(v.begin(), 2));
}

template <typename ExPolicy>
void test_needle_sentinel(ExPolicy&& policy)
{
    std::vector<int> const v = {1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<int> const needle = {9, 6, 4};

    // the needle's end is std::default_sentinel, its iterator counted
    std::counted_iterator<std::vector<int>::const_iterator> const s_first(
        needle.begin(), static_cast<std::ptrdiff_t>(needle.size()));
    auto const result = hpx::ranges::find_first_of(
        policy, v.begin(), v.end(), s_first, std::default_sentinel);
    HPX_TEST(result == std::next(v.begin(), 3));
}

int hpx_main()
{
    test_array_value(hpx::execution::seq);
    test_array_value(hpx::execution::par);
    test_function_value(hpx::execution::seq);
    test_function_value(hpx::execution::par);
    test_needle_sentinel(hpx::execution::seq);
    test_needle_sentinel(hpx::execution::par);
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
