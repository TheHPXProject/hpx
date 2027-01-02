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
template <typename ExPolicy, typename T, typename Op>
void test_inclusive_scan(ExPolicy const& policy, scan_range const& range,
    std::vector<T> const& values, T const& init, Op op)
{
    std::vector<T> expected(values.size());
    std::inclusive_scan(
        values.begin(), values.end(), expected.begin(), op, init);

    test_scan("inclusive_scan", range, values, expected,
        [&](auto first, auto last, auto dest) {
            return hpx::inclusive_scan(policy, first, last, dest, op, init);
        });
}

template <typename ExPolicy, typename T, typename Op, typename Conv>
void test_transform_inclusive_scan(ExPolicy const& policy,
    scan_range const& range, std::vector<T> const& values, T const& init, Op op,
    Conv conv)
{
    std::vector<T> expected(values.size());
    std::transform_inclusive_scan(
        values.begin(), values.end(), expected.begin(), op, conv, init);

    test_scan("transform_inclusive_scan", range, values, expected,
        [&](auto first, auto last, auto dest) {
            return hpx::transform_inclusive_scan(
                policy, first, last, dest, op, conv, init);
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

        test_inclusive_scan(seq, range, strings, init, concatenate{});
        test_inclusive_scan(par, range, strings, init, concatenate{});

        test_transform_inclusive_scan(
            seq, range, strings, init, concatenate{}, parenthesize{});
        test_transform_inclusive_scan(
            par, range, strings, init, concatenate{}, parenthesize{});
        test_transform_inclusive_scan(
            seq(task), range, strings, init, concatenate{}, parenthesize{});
        test_transform_inclusive_scan(
            par(task), range, strings, init, concatenate{}, parenthesize{});
    }

    return hpx::util::report_errors();
}
#endif
