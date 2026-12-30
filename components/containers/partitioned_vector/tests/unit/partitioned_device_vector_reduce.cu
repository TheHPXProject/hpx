//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/hpx_main.hpp>

#include "partitioned_device_vector_test.hpp"

#include <functional>
#include <numeric>

HPX_REGISTER_PARTITIONED_VECTOR(
    int, thrust::device_vector<int>, int_device_vector)

struct maximum
{
    __host__ __device__ int operator()(int lhs, int rhs) const
    {
        return lhs < rhs ? rhs : lhs;
    }
};

int main()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> const expected = make_expected();

    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        auto v_first = v.begin() + first;
        auto v_last = v.begin() + last;
        auto expected_first = expected.begin() + first;
        auto expected_last = expected.begin() + last;

        HPX_TEST_EQ(hpx::reduce(hpx::thrust::thrust_device, v_first, v_last,
                        1000, std::plus<int>{}),
            std::reduce(expected_first, expected_last, 1000, std::plus<int>{}));

        HPX_TEST_EQ(hpx::reduce(hpx::thrust::thrust_device, v_first, v_last,
                        -1, maximum{}),
            std::reduce(expected_first, expected_last, -1, maximum{}));

        HPX_TEST_EQ(hpx::reduce(hpx::thrust::thrust_device, v_first, v_last,
                        0.5),
            std::reduce(expected_first, expected_last, 0.5));

        HPX_TEST_EQ(
            hpx::reduce(hpx::thrust::thrust_device, v_first, v_last),
            std::reduce(expected_first, expected_last));
    }

    verify(v, expected);

    return hpx::util::report_errors();
}
