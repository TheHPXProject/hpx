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
#include <functional>

HPX_REGISTER_PARTITIONED_VECTOR(
    int, thrust::device_vector<int>, int_device_vector)

template <typename... Comp>
void test_minmax_element(partitioned_device_vector const& v,
    std::vector<int> const& expected, Comp... comp)
{
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        auto const result = hpx::minmax_element(hpx::thrust::thrust_device,
            v.begin() + first, v.begin() + last, comp...);
        auto const expected_result = std::minmax_element(
            expected.begin() + first, expected.begin() + last, comp...);
        HPX_TEST_EQ(
            result.min - v.begin(), expected_result.first - expected.begin());
        HPX_TEST_EQ(
            result.max - v.begin(), expected_result.second - expected.begin());
    }
}

int main()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    test_minmax_element(v, expected);
    test_minmax_element(v, expected, std::greater<>{});

    std::vector<int> const values = {-1, 100};
    std::vector<std::size_t> const edges = partition_edges(v);
    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        int const old_value = expected[pos];
        for (std::size_t j = 0; j != values.size(); ++j)
        {
            int const value = values[j];
            set_element(v, expected, pos, value);
            test_minmax_element(v, expected);
            test_minmax_element(v, expected, std::greater<>{});
        }
        set_element(v, expected, pos, old_value);
    }

    verify(v, expected);

    return hpx::util::report_errors();
}
