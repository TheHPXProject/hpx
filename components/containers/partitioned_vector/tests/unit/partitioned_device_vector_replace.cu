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

void replace_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    int old_value = 0;
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        int const new_value = 100 + old_value;
        hpx::replace(hpx::thrust::thrust_device, v.begin() + first,
            v.begin() + last, old_value, new_value);
        std::replace(expected.begin() + first, expected.begin() + last,
            old_value, new_value);
        verify(v, expected);
        ++old_value;
    }
}

void replace_if_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    int bound = 1;
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        int const new_value = 100 + bound;
        hpx::replace_if(hpx::thrust::thrust_device, v.begin() + first,
            v.begin() + last, less_than{bound}, new_value);
        std::replace_if(expected.begin() + first, expected.begin() + last,
            less_than{bound}, new_value);
        verify(v, expected);
        bound += 2;
    }
}

int main()
{
    replace_tests();
    replace_if_tests();

    return hpx::util::report_errors();
}
