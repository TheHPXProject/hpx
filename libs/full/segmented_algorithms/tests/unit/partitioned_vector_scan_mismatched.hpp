//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The scan algorithms scan every input segment separately and merge the results
// if the input and the output are partitioned differently. The utilities below
// are used to verify that this preserves the order of the operands and applies
// the conversion function.

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <iterator>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// associative, but not commutative
struct concatenate
{
    std::string operator()(std::string const& lhs, std::string const& rhs) const
    {
        return lhs + rhs;
    }
};

struct parenthesize
{
    std::string operator()(std::string const& value) const
    {
        return "(" + value + ")";
    }
};

///////////////////////////////////////////////////////////////////////////////
inline std::vector<std::string> make_strings(std::size_t size)
{
    std::vector<std::string> values(size);
    for (std::size_t i = 0; i != size; ++i)
        values[i] = std::string(1, static_cast<char>('a' + i % 26));
    return values;
}

///////////////////////////////////////////////////////////////////////////////
// Describes which elements are scanned and where the results are stored.
struct scan_range
{
    std::size_t size;
    std::size_t in_offset;
    std::size_t out_offset;
    std::size_t in_partitions;
    std::size_t out_partitions;
};

inline constexpr scan_range scan_ranges[] = {
    // different number of partitions
    {13, 0, 0, 4, 3},
    {200, 0, 0, 3, 4},
    // same partitioning, but the output starts at a different position
    {13, 0, 2, 4, 4},
    // scan starts in the middle of a segment
    {13, 2, 0, 4, 3},
    // every input segment holds a single element
    {4, 0, 0, 4, 2},
    // all elements are in the same segment
    {5, 0, 0, 1, 2},
    {1, 0, 1, 1, 1},
};

// input and output are partitioned the same
inline constexpr scan_range equal_scan_ranges[] = {
    {13, 0, 0, 4, 4},
    {200, 0, 0, 3, 3},
    // scan starts in the middle of a segment
    {13, 2, 2, 4, 4},
    // every segment holds a single element
    {4, 0, 0, 4, 4},
    // all elements are in the same segment
    {5, 0, 0, 1, 1},
    {1, 0, 0, 1, 1},
};

// Run the given segmented scan and compare the outcome with the expected values
template <typename T, typename Result, typename Scan>
void test_scan(char const* name, scan_range const& range,
    std::vector<T> const& values, std::vector<Result> const& expected,
    Scan&& scan)
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();

    hpx::partitioned_vector<T> in(range.in_offset + range.size,
        hpx::container_layout(range.in_partitions, localities));
    hpx::partitioned_vector<Result> out(range.out_offset + range.size,
        hpx::container_layout(range.out_partitions, localities));

    for (std::size_t i = 0; i != range.size; ++i)
        in.set_value(hpx::launch::sync, range.in_offset + i, values[i]);

    auto const first = std::next(in.begin(), range.in_offset);
    auto const dest = std::next(out.begin(), range.out_offset);

    auto result = scan(first, in.end(), dest);
    if constexpr (hpx::traits::is_future_v<decltype(result)>)
        HPX_TEST(result.get() == out.end());
    else
        HPX_TEST(result == out.end());

    std::vector<Result> actual(range.size);
    for (std::size_t i = 0; i != range.size; ++i)
        actual[i] = out.get_value(hpx::launch::sync, range.out_offset + i);

    HPX_TEST_MSG(actual == expected, name);
}

#endif
