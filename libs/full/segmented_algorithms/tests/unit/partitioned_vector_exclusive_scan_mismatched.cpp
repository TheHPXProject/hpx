//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_scan.hpp>
#include <hpx/include/parallel_transform_scan.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/modules/testing.hpp>

#include "partitioned_vector_scan_mismatched.hpp"

#include <cstddef>
#include <numeric>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// a default constructed value is not the identity of this operation
struct multiply
{
    double operator()(double lhs, double rhs) const
    {
        return lhs * rhs;
    }
};

///////////////////////////////////////////////////////////////////////////////
template <typename ExPolicy, typename T, typename Op>
void test_exclusive_scan(ExPolicy const& policy, scan_range const& range,
    std::vector<T> const& values, T const& init, Op op)
{
    std::vector<T> expected(values.size());
    std::exclusive_scan(
        values.begin(), values.end(), expected.begin(), init, op);

    test_scan("exclusive_scan", range, values, expected,
        [&](auto first, auto last, auto dest) {
            return hpx::exclusive_scan(policy, first, last, dest, init, op);
        });
}

template <typename ExPolicy, typename T, typename Op, typename Conv>
void test_transform_exclusive_scan(ExPolicy const& policy,
    scan_range const& range, std::vector<T> const& values, T const& init, Op op,
    Conv conv)
{
    std::vector<T> expected(values.size());
    std::transform_exclusive_scan(
        values.begin(), values.end(), expected.begin(), init, op, conv);

    test_scan("transform_exclusive_scan", range, values, expected,
        [&](auto first, auto last, auto dest) {
            return hpx::transform_exclusive_scan(
                policy, first, last, dest, init, op, conv);
        });
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    using namespace hpx::execution;

    for (scan_range const& range : scan_ranges)
    {
        auto const strings = make_strings(range.size);
        std::string const init = "X";

        test_exclusive_scan(seq, range, strings, init, concatenate{});
        test_exclusive_scan(par, range, strings, init, concatenate{});

        test_transform_exclusive_scan(
            seq, range, strings, init, concatenate{}, parenthesize{});
        test_transform_exclusive_scan(
            par, range, strings, init, concatenate{}, parenthesize{});
        test_transform_exclusive_scan(
            seq(task), range, strings, init, concatenate{}, parenthesize{});
        test_transform_exclusive_scan(
            par(task), range, strings, init, concatenate{}, parenthesize{});

        std::vector<double> const doubles(range.size, 2.0);
        test_exclusive_scan(seq, range, doubles, 3.0, multiply{});
        test_exclusive_scan(par, range, doubles, 3.0, multiply{});
    }

    return hpx::util::report_errors();
}
#endif
