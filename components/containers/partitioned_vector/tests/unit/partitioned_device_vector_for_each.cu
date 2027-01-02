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

struct add_one
{
    __host__ __device__ void operator()(int& val) const
    {
        ++val;
    }
};

int main()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        hpx::for_each(hpx::thrust::thrust_device, v.begin() + first,
            v.begin() + last, add_one{});
        std::for_each(
            expected.begin() + first, expected.begin() + last, add_one{});
        verify(v, expected);
    }

    return hpx::util::report_errors();
}
