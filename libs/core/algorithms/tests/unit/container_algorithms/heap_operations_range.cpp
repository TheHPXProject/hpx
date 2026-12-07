//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <concepts>
#include <functional>
#include <iterator>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

struct value
{
    int key;
};

void test_projection_and_range()
{
    std::vector<value> values{{4}, {1}, {3}, {2}};
    std::ranges::make_heap(values, std::ranges::less{}, &value::key);

    values.push_back({5});
    HPX_TEST(hpx::ranges::push_heap(values, std::ranges::less{}, &value::key) ==
        values.end());
    HPX_TEST_EQ(values.front().key, 5);

    HPX_TEST(hpx::ranges::pop_heap(values, std::ranges::less{}, &value::key) ==
        values.end());
    HPX_TEST_EQ(values.back().key, 5);
    values.pop_back();

    HPX_TEST(hpx::ranges::sort_heap(values, std::ranges::less{}, &value::key) ==
        values.end());
    HPX_TEST(std::ranges::is_sorted(values, std::ranges::less{}, &value::key));
}

void test_iterator_and_sentinel()
{
    int values[]{3, 1, 2, 4};
    auto first = std::counted_iterator(values, 4);
    HPX_TEST(hpx::ranges::push_heap(first, std::default_sentinel) == first + 4);
    HPX_TEST_EQ(values[0], 4);

    HPX_TEST(hpx::ranges::pop_heap(first, std::default_sentinel) == first + 4);
    HPX_TEST_EQ(values[3], 4);

    HPX_TEST(hpx::ranges::sort_heap(first, first + 3) == first + 3);
    HPX_TEST(std::is_sorted(values, values + 3));
}

void test_custom_comparator_and_short_ranges()
{
    std::vector<int> values{2, 3, 1};
    std::ranges::make_heap(values, std::ranges::greater{});
    values.push_back(0);
    HPX_TEST(hpx::ranges::push_heap(values.begin(), values.end(),
                 std::ranges::greater{}) == values.end());
    HPX_TEST_EQ(values.front(), 0);
    HPX_TEST(
        hpx::ranges::pop_heap(values, std::ranges::greater{}) == values.end());
    HPX_TEST_EQ(values.back(), 0);
    values.pop_back();
    HPX_TEST(
        hpx::ranges::sort_heap(values, std::ranges::greater{}) == values.end());
    HPX_TEST(std::ranges::is_sorted(values, std::ranges::greater{}));

    std::vector<int> empty;
    HPX_TEST(hpx::ranges::pop_heap(empty) == empty.end());
    HPX_TEST(hpx::ranges::sort_heap(empty) == empty.end());

    std::vector<int> one{7};
    HPX_TEST(hpx::ranges::push_heap(one) == one.end());
    HPX_TEST(hpx::ranges::pop_heap(one) == one.end());
    HPX_TEST(hpx::ranges::sort_heap(one) == one.end());
    HPX_TEST_EQ(one.front(), 7);
}

static_assert(std::same_as<decltype(hpx::ranges::push_heap(
                               std::declval<std::vector<int>&>())),
    std::vector<int>::iterator>);
static_assert(std::same_as<decltype(hpx::ranges::push_heap(
                               std::declval<std::vector<int>>())),
    std::ranges::dangling>);

int main()
{
    test_projection_and_range();
    test_iterator_and_sentinel();
    test_custom_comparator_and_short_ranges();
    return hpx::util::report_errors();
}
