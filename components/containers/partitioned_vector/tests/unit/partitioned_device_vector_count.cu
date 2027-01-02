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

int main()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> const expected = make_expected();

    std::vector<int> const values = {0, 3, 9, 100};
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        for (std::size_t j = 0; j != values.size(); ++j)
        {
            int const value = values[j];
            auto const result = hpx::count(hpx::thrust::thrust_device,
                v.begin() + first, v.begin() + last, value);
            HPX_TEST_EQ(result,
                std::count(
                    expected.begin() + first, expected.begin() + last, value));
        }
    }

    verify(v, expected);

    return hpx::util::report_errors();
}
