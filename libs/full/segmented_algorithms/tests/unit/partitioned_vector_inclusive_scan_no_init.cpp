//  Copyright (c) 2026 Harshit Saini
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Without an initial value inclusive_scan and transform_inclusive_scan start
// with the first element. A value-initialized T must not take part in the scan,
// it isn't the identity of every operation.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/parallel_scan.hpp>
#include <hpx/include/parallel_transform_scan.hpp>
#include <hpx/include/partitioned_vector_predef.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include "partitioned_vector_scan_mismatched.hpp"

#include <cstddef>
#include <functional>
#include <numeric>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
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

// non-zero values, their product doesn't overflow
std::vector<int> make_factors(std::size_t size)
{
    std::vector<int> values(size);
    for (std::size_t i = 0; i != size; ++i)
        values[i] = i % 10 == 0 ? 2 : (i % 3 == 0 ? -1 : 1);
    return values;
}

///////////////////////////////////////////////////////////////////////////////
// policy is empty for the overloads without an execution policy
template <typename... ExPolicy>
void test_no_init(scan_range const& range, ExPolicy const&... policy)
{
    std::multiplies<int> const op;
    std::negate<int> const conv;

    auto const values = make_factors(range.size);
    std::vector<int> expected(values.size());

    std::inclusive_scan(values.begin(), values.end(), expected.begin(), op);
    test_scan("inclusive_scan", range, values, expected,
        [&](auto first, auto last, auto dest) {
            return hpx::inclusive_scan(policy..., first, last, dest, op);
        });

    std::transform_inclusive_scan(
        values.begin(), values.end(), expected.begin(), op, conv);
    test_scan("transform_inclusive_scan", range, values, expected,
        [&](auto first, auto last, auto dest) {
            return hpx::transform_inclusive_scan(
                policy..., first, last, dest, op, conv);
        });
}

template <typename ExPolicy>
void test_no_init_in_place(ExPolicy const& policy)
{
    auto const values = make_factors(13);
    std::vector<int> expected(values.size());
    std::inclusive_scan(
        values.begin(), values.end(), expected.begin(), std::multiplies<int>{});

    hpx::partitioned_vector<int> v(
        values.size(), hpx::container_layout(4, hpx::find_all_localities()));
    for (std::size_t i = 0; i != values.size(); ++i)
        v.set_value(hpx::launch::sync, i, values[i]);

    hpx::inclusive_scan(
        policy, v.begin(), v.end(), v.begin(), std::multiplies<int>{});

    for (std::size_t i = 0; i != values.size(); ++i)
        HPX_TEST_EQ(v.get_value(hpx::launch::sync, i), expected[i]);
}

void test_no_init_policies(scan_range const& range)
{
    using namespace hpx::execution;

    test_no_init(range);
    test_no_init(range, seq);
    test_no_init(range, par);
    test_no_init(range, seq(task));
    test_no_init(range, par(task));
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    for (scan_range const& range : equal_scan_ranges)
        test_no_init_policies(range);

    // input and output are partitioned differently
    for (scan_range const& range : scan_ranges)
        test_no_init_policies(range);

    test_no_init_in_place(hpx::execution::seq);
    test_no_init_in_place(hpx::execution::par);

    return hpx::util::report_errors();
}
#endif
