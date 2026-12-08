//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <functional>
#include <vector>

void test_default_comparator()
{
    std::vector<int> values{4, 1, 3, 2};
    std::make_heap(values.begin(), values.end());

    values.push_back(5);
    hpx::push_heap(values.begin(), values.end());
    HPX_TEST_EQ(values.front(), 5);
    HPX_TEST(std::is_heap(values.begin(), values.end()));

    hpx::pop_heap(values.begin(), values.end());
    HPX_TEST_EQ(values.back(), 5);
    HPX_TEST(std::is_heap(values.begin(), values.end() - 1));
    values.pop_back();

    hpx::sort_heap(values.begin(), values.end());
    HPX_TEST(std::is_sorted(values.begin(), values.end()));
}

void test_custom_comparator()
{
    std::vector<int> values{4, 1, 3, 2};
    std::make_heap(values.begin(), values.end(), std::greater<>{});

    values.push_back(0);
    hpx::push_heap(values.begin(), values.end(), std::greater<>{});
    HPX_TEST_EQ(values.front(), 0);

    hpx::pop_heap(values.begin(), values.end(), std::greater<>{});
    HPX_TEST_EQ(values.back(), 0);
    values.pop_back();

    hpx::sort_heap(values.begin(), values.end(), std::greater<>{});
    HPX_TEST(std::is_sorted(values.begin(), values.end(), std::greater<>{}));
}

void test_proxy_iterator()
{
    std::vector<bool> values{true, false, true, false};
    std::make_heap(values.begin(), values.end());

    values.push_back(true);
    hpx::push_heap(values.begin(), values.end());
    HPX_TEST(std::is_heap(values.begin(), values.end()));

    hpx::pop_heap(values.begin(), values.end());
    HPX_TEST_EQ(values.back(), true);
    values.pop_back();

    hpx::sort_heap(values.begin(), values.end());
    HPX_TEST(std::is_sorted(values.begin(), values.end()));
}

void test_short_ranges()
{
    std::vector<int> empty;
    hpx::sort_heap(empty.begin(), empty.end());

    std::vector<int> one{7};
    hpx::push_heap(one.begin(), one.end());
    hpx::pop_heap(one.begin(), one.end());
    hpx::sort_heap(one.begin(), one.end());
    HPX_TEST_EQ(one.front(), 7);
}

int main()
{
    test_default_comparator();
    test_custom_comparator();
    test_proxy_iterator();
    test_short_ranges();
    return hpx::util::report_errors();
}
