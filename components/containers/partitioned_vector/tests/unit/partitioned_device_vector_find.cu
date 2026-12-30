//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/hpx_main.hpp>

#include "partitioned_device_vector_test.hpp"

#include <algorithm>
#include <cstddef>

HPX_REGISTER_PARTITIONED_VECTOR(
    int, thrust::device_vector<int>, int_device_vector)

void test_find(partitioned_device_vector const& v,
    std::vector<int> const& expected, int value)
{
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        auto const result = hpx::find(hpx::thrust::thrust_device,
            v.begin() + first, v.begin() + last, value);
        auto const expected_result = std::find(
            expected.begin() + first, expected.begin() + last, value);
        HPX_TEST_EQ(result - v.begin(), expected_result - expected.begin());
    }
}

void test_find_if(partitioned_device_vector const& v,
    std::vector<int> const& expected, int bound)
{
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        auto const result = hpx::find_if(hpx::thrust::thrust_device,
            v.begin() + first, v.begin() + last, less_than{bound});
        auto const expected_result = std::find_if(expected.begin() + first,
            expected.begin() + last, less_than{bound});
        HPX_TEST_EQ(result - v.begin(), expected_result - expected.begin());
    }
}

void test_find_if_not(partitioned_device_vector const& v,
    std::vector<int> const& expected, int bound)
{
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        auto const result = hpx::find_if_not(hpx::thrust::thrust_device,
            v.begin() + first, v.begin() + last, less_than{bound});
        auto const expected_result = std::find_if_not(expected.begin() + first,
            expected.begin() + last, less_than{bound});
        HPX_TEST_EQ(result - v.begin(), expected_result - expected.begin());
    }
}

void find_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    std::vector<int> const values = {0, 3, 9, 100};
    for (std::size_t i = 0; i != values.size(); ++i)
    {
        int const value = values[i];
        test_find(v, expected, value);
    }

    std::vector<std::size_t> const edges = partition_edges(v);
    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        int const old_value = expected[pos];
        set_element(v, expected, pos, 100);
        test_find(v, expected, 100);
        set_element(v, expected, pos, old_value);
    }

    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        set_element(v, expected, pos, 100);
    }
    test_find(v, expected, 100);

    verify(v, expected);
}

void find_if_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    std::vector<int> const bounds = {0, 1, 10};
    for (std::size_t i = 0; i != bounds.size(); ++i)
    {
        int const bound = bounds[i];
        test_find_if(v, expected, bound);
    }

    std::vector<std::size_t> const edges = partition_edges(v);
    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        int const old_value = expected[pos];
        set_element(v, expected, pos, -1);
        test_find_if(v, expected, 0);
        set_element(v, expected, pos, old_value);
    }

    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        set_element(v, expected, pos, -1);
    }
    test_find_if(v, expected, 0);

    verify(v, expected);
}

void find_if_not_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    std::vector<int> const bounds = {0, 9, 10};
    for (std::size_t i = 0; i != bounds.size(); ++i)
    {
        int const bound = bounds[i];
        test_find_if_not(v, expected, bound);
    }

    std::vector<std::size_t> const edges = partition_edges(v);
    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        int const old_value = expected[pos];
        set_element(v, expected, pos, 100);
        test_find_if_not(v, expected, 10);
        set_element(v, expected, pos, old_value);
    }

    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        set_element(v, expected, pos, 100);
    }
    test_find_if_not(v, expected, 10);

    verify(v, expected);
}

int main()
{
    find_tests();
    find_if_tests();
    find_if_not_tests();

    return hpx::util::report_errors();
}
