//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/hpx_main.hpp>

#include "partitioned_device_vector_test.hpp"

#include <algorithm>

HPX_REGISTER_PARTITIONED_VECTOR(
    int, thrust::device_vector<int>, int_device_vector)

void fill_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    int value = 100;
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        hpx::fill(hpx::thrust::thrust_device, v.begin() + first,
            v.begin() + last, value);
        std::fill(expected.begin() + first, expected.begin() + last, value);
        verify(v, expected);
        ++value;
    }
}

void fill_n_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    int value = 100;
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        auto const result = hpx::fill_n(
            hpx::thrust::thrust_device, v.begin() + first, last - first, value);
        std::fill_n(expected.begin() + first, last - first, value);
        HPX_TEST(result == v.begin() + last);
        verify(v, expected);
        ++value;
    }

    auto const result =
        hpx::fill_n(hpx::thrust::thrust_device, v.begin() + 1, -1, value);
    HPX_TEST(result == v.begin() + 1);
    verify(v, expected);
}

int main()
{
    fill_tests();
    fill_n_tests();

    return hpx::util::report_errors();
}
