//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Segmented adjacent_find must not look at elements outside of the given
// range: neither if there is no match, nor if the range ends between segments.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_adjacent_find.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <numeric>
#include <vector>

// four segments with 4, 4, 4, and 1 elements
constexpr std::ptrdiff_t num_elements = 13;
constexpr std::size_t num_segments = 4;

// compare the results for all subranges with those of std::adjacent_find
void test_subranges(std::vector<int> const& values)
{
    hpx::partitioned_vector<int> v(values.size(),
        hpx::container_layout(num_segments, hpx::find_all_localities()));
    std::copy(values.begin(), values.end(), v.begin());

    for (std::ptrdiff_t first = 0; first <= num_elements; ++first)
    {
        for (std::ptrdiff_t last = first; last <= num_elements; ++last)
        {
            auto const expected = std::adjacent_find(values.begin() + first,
                                      values.begin() + last) -
                values.begin();

            auto const b = v.begin() + first;
            auto const e = v.begin() + last;

            // the segmented version is used only if a predicate is given
            std::equal_to<int> const pred;

            using namespace hpx::execution;
            HPX_TEST_EQ(hpx::adjacent_find(b, e, pred) - v.begin(), expected);
            HPX_TEST_EQ(
                hpx::adjacent_find(seq, b, e, pred) - v.begin(), expected);
            HPX_TEST_EQ(
                hpx::adjacent_find(par, b, e, pred) - v.begin(), expected);
            HPX_TEST_EQ(
                hpx::adjacent_find(seq(task), b, e, pred).get() - v.begin(),
                expected);
            HPX_TEST_EQ(
                hpx::adjacent_find(par(task), b, e, pred).get() - v.begin(),
                expected);
        }
    }
}

int main()
{
    std::vector<int> values(num_elements);
    std::iota(values.begin(), values.end(), 0);

    // no equal neighbors
    test_subranges(values);

    // one pair of equal neighbors, at each position
    for (std::ptrdiff_t i = 1; i != num_elements; ++i)
    {
        std::vector<int> with_pair = values;
        with_pair[i] = with_pair[i - 1];
        test_subranges(with_pair);
    }

    return hpx::util::report_errors();
}
#endif
