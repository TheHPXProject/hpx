//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Without an initial value the results of transform_inclusive_scan have the
// type returned by the conversion function. They must not be converted to the
// type of the input.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_transform_scan.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/testing.hpp>

#include "partitioned_vector_scan_mismatched.hpp"

#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <vector>

struct halve
{
    double operator()(int value) const
    {
        return value * 0.5;
    }
};

// policy is empty for the overload without an execution policy
template <typename... ExPolicy>
void test_convert(scan_range const& range, ExPolicy const&... policy)
{
    std::multiplies<> const op;
    halve const conv;

    // the converted values are powers of two, all products are exact
    constexpr int factors[] = {1, 4, 2, 2, 1};
    std::vector<int> values(range.size);
    for (std::size_t i = 0; i != values.size(); ++i)
        values[i] = factors[i % std::size(factors)];

    std::vector<double> expected(values.size());
    std::transform_inclusive_scan(
        values.begin(), values.end(), expected.begin(), op, conv);

    test_scan("transform_inclusive_scan, int to double", range, values,
        expected, [&](auto first, auto last, auto dest) {
            return hpx::transform_inclusive_scan(
                policy..., first, last, dest, op, conv);
        });
}

void test_convert_policies(scan_range const& range)
{
    using namespace hpx::execution;

    test_convert(range);
    test_convert(range, seq);
    test_convert(range, par);
    test_convert(range, seq(task));
    test_convert(range, par(task));
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    for (scan_range const& range : equal_scan_ranges)
        test_convert_policies(range);

    // input and output are partitioned differently
    for (scan_range const& range : scan_ranges)
        test_convert_policies(range);

    return hpx::util::report_errors();
}
#endif
