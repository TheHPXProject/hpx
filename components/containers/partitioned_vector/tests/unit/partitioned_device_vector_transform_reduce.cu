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

struct square
{
    template <typename T>
    __host__ __device__ auto operator()(T const& val) const
    {
        return val * val;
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
        auto const v_first = v.begin() + first;
        auto const v_last = v.begin() + last;
        auto const expected_first = expected.begin() + first;
        auto const expected_last = expected.begin() + last;

        HPX_TEST_EQ(hpx::transform_reduce(hpx::thrust::thrust_device, v_first,
                        v_last, 1000, std::plus<int>{}, square{}),
            std::transform_reduce(expected_first, expected_last, 1000,
                std::plus<int>{}, square{}));

        HPX_TEST_EQ(hpx::transform_reduce(hpx::thrust::thrust_device, v_first,
                        v_last, 1000LL, std::plus<>{}, square{}),
            std::transform_reduce(expected_first, expected_last, 1000LL,
                std::plus<>{}, square{}));
    }

    verify(v, expected);

    return hpx::util::report_errors();
}
