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

struct constant_generator
{
    int value = 0;

    __host__ __device__ int operator()() const
    {
        return value;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value;
    }
};

void generate_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    int value = 100;
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        hpx::generate(hpx::thrust::thrust_device, v.begin() + first,
            v.begin() + last, constant_generator{value});
        std::generate(expected.begin() + first, expected.begin() + last,
            constant_generator{value});
        verify(v, expected);
        ++value;
    }
}

void generate_n_tests()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    int value = 100;
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        auto const result = hpx::generate_n(hpx::thrust::thrust_device,
            v.begin() + first, last - first, constant_generator{value});
        std::generate_n(
            expected.begin() + first, last - first, constant_generator{value});
        HPX_TEST(result == v.begin() + last);
        verify(v, expected);
        ++value;
    }

    auto const result = hpx::generate_n(hpx::thrust::thrust_device,
        v.begin() + 1, -1, constant_generator{value});
    HPX_TEST(result == v.begin() + 1);
    verify(v, expected);
}

int main()
{
    generate_tests();
    generate_n_tests();

    return hpx::util::report_errors();
}
