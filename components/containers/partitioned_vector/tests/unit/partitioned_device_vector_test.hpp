//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/algorithm.hpp>
#include <hpx/include/partitioned_vector.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thrust.hpp>

#include <hpx/components/containers/partitioned_vector_thrust/partitioned_vector_thrust.hpp>

#include <thrust/device_vector.h>

#include <cstddef>
#include <vector>

using partitioned_device_vector =
    hpx::partitioned_vector<int, thrust::device_vector<int>>;

constexpr std::size_t test_size = 100;

inline int initial_value(std::size_t i)
{
    return static_cast<int>(i % 10);
}

inline partitioned_device_vector make_partitioned_device_vector()
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    partitioned_device_vector v(
        test_size, hpx::container_layout(2 * localities.size(), localities));

    for (std::size_t i = 0; i != test_size; ++i)
    {
        v.set_value(hpx::launch::sync, i, initial_value(i));
    }
    return v;
}

inline std::vector<int> make_expected()
{
    std::vector<int> expected(test_size);
    for (std::size_t i = 0; i != test_size; ++i)
    {
        expected[i] = initial_value(i);
    }
    return expected;
}

struct test_range
{
    std::ptrdiff_t first;
    std::ptrdiff_t last;
};

inline std::vector<test_range> test_ranges(partitioned_device_vector const& v)
{
    auto const size = static_cast<std::ptrdiff_t>(v.size());
    auto const boundary =
        static_cast<std::ptrdiff_t>(v.get_partition_sizes().front());

    return {
        {boundary, boundary},
        {1, 2},
        {1, size - 1},
        {0, boundary},
        {boundary, size},
        {0, size},
    };
}

inline std::vector<std::size_t> partition_edges(
    partitioned_device_vector const& v)
{
    std::vector<std::size_t> edges;
    std::size_t first = 0;
    std::vector<std::size_t> const sizes = v.get_partition_sizes();
    for (std::size_t i = 0; i != sizes.size(); ++i)
    {
        std::size_t const size = sizes[i];
        edges.push_back(first);
        edges.push_back(first + size - 1);
        first += size;
    }
    return edges;
}

inline void set_element(partitioned_device_vector& v,
    std::vector<int>& expected, std::size_t pos, int value)
{
    v.set_value(hpx::launch::sync, pos, value);
    expected[pos] = value;
}

template <typename F>
void set_elements(
    partitioned_device_vector& v, std::vector<int>& expected, F value_of)
{
    for (std::size_t i = 0; i != test_size; ++i)
    {
        set_element(v, expected, i, value_of(i));
    }
}

struct less_than
{
    int bound = 0;

    __host__ __device__ bool operator()(int val) const
    {
        return val < bound;
    }

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & bound;
    }
};

inline void verify(
    partitioned_device_vector const& v, std::vector<int> const& expected)
{
    HPX_TEST_EQ(v.size(), expected.size());
    for (std::size_t i = 0; i != expected.size(); ++i)
    {
        HPX_TEST_EQ(v.get_value(hpx::launch::sync, i), expected[i]);
    }
}
