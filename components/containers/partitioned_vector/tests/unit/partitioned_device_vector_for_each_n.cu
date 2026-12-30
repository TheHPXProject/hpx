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

struct times_two
{
    __host__ __device__ void operator()(int& val) const
    {
        val *= 2;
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
        auto const result = hpx::for_each_n(hpx::thrust::thrust_device,
            v.begin() + first, last - first, times_two{});
        std::for_each_n(expected.begin() + first, last - first, times_two{});
        HPX_TEST(result == v.begin() + last);
        verify(v, expected);
    }

    auto const result = hpx::for_each_n(
        hpx::thrust::thrust_device, v.begin() + 1, -1, times_two{});
    HPX_TEST(result == v.begin() + 1);
    verify(v, expected);

    return hpx::util::report_errors();
}
