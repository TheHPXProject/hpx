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

void test_none_of(partitioned_device_vector const& v,
    std::vector<int> const& expected, int bound)
{
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        HPX_TEST_EQ(hpx::none_of(hpx::thrust::thrust_device,
                        v.begin() + first, v.begin() + last, less_than{bound}),
            std::none_of(expected.begin() + first, expected.begin() + last,
                less_than{bound}));
    }
}

int main()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    std::vector<int> const bounds = {0, 1, 10};
    for (std::size_t i = 0; i != bounds.size(); ++i)
    {
        int const bound = bounds[i];
        test_none_of(v, expected, bound);
    }

    std::vector<std::size_t> const edges = partition_edges(v);
    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        int const old_value = expected[pos];
        set_element(v, expected, pos, -1);
        test_none_of(v, expected, 0);
        set_element(v, expected, pos, old_value);
    }

    verify(v, expected);

    return hpx::util::report_errors();
}
