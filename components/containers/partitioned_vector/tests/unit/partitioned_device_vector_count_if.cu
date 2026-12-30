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

    std::vector<int> const bounds = {0, 4, 10};
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        for (std::size_t j = 0; j != bounds.size(); ++j)
        {
            int const bound = bounds[j];
            auto const result = hpx::count_if(hpx::thrust::thrust_device,
                v.begin() + first, v.begin() + last, less_than{bound});
            HPX_TEST_EQ(result,
                std::count_if(expected.begin() + first,
                    expected.begin() + last, less_than{bound}));
        }
    }

    verify(v, expected);

    return hpx::util::report_errors();
}
