//  Copyright (c) 2026 Ryan Thomas
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/hpx_main.hpp>

#include "partitioned_device_vector_test.hpp"

#include <algorithm>
#include <cstddef>
#include <functional>

HPX_REGISTER_PARTITIONED_VECTOR(
    int, thrust::device_vector<int>, int_device_vector)

template <typename... Comp>
void test_is_sorted(partitioned_device_vector const& v,
    std::vector<int> const& expected, Comp... comp)
{
    std::vector<test_range> const ranges = test_ranges(v);
    for (std::size_t i = 0; i != ranges.size(); ++i)
    {
        auto const [first, last] = ranges[i];
        HPX_TEST_EQ(hpx::is_sorted(hpx::thrust::thrust_device,
                        v.begin() + first, v.begin() + last, comp...),
            std::is_sorted(
                expected.begin() + first, expected.begin() + last, comp...));
    }
}

int main()
{
    partitioned_device_vector v = make_partitioned_device_vector();
    std::vector<int> expected = make_expected();

    test_is_sorted(v, expected);

    set_elements(
        v, expected, [](std::size_t i) { return static_cast<int>(i); });
    test_is_sorted(v, expected);
    std::vector<std::size_t> const edges = partition_edges(v);
    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        int const old_value = expected[pos];
        set_element(v, expected, pos, -1);
        test_is_sorted(v, expected);
        set_element(v, expected, pos, old_value);
    }

    set_elements(v, expected,
        [](std::size_t i) { return static_cast<int>(test_size - i); });
    test_is_sorted(v, expected, std::greater<>{});
    for (std::size_t i = 0; i != edges.size(); ++i)
    {
        std::size_t const pos = edges[i];
        int const old_value = expected[pos];
        set_element(v, expected, pos, static_cast<int>(test_size) + 1);
        test_is_sorted(v, expected, std::greater<>{});
        set_element(v, expected, pos, old_value);
    }

    verify(v, expected);

    return hpx::util::report_errors();
}
