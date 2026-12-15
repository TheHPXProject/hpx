//  Copyright (c) 2026 LSUDOKO
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The algorithms based on the scan partitioner returned wrong results with
// auto_chunk_size and persistent_auto_chunk_size: the result of the chunk used
// for measuring was combined with the initial value twice, and the following
// chunks were started with the partial result of the chunk before them (see
// #8483).

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <vector>

constexpr std::size_t num_elements = 10007;

template <typename ExPolicy>
void test_scans(ExPolicy&& policy)
{
    std::vector<int> v(num_elements);
    std::iota(v.begin(), v.end(), 0);

    std::vector<int> result(num_elements), expected(num_elements);

    hpx::inclusive_scan(policy, v.begin(), v.end(), result.begin());
    std::inclusive_scan(v.begin(), v.end(), expected.begin());
    HPX_TEST(result == expected);

    hpx::inclusive_scan(
        policy, v.begin(), v.end(), result.begin(), std::plus<>(), 5);
    std::inclusive_scan(v.begin(), v.end(), expected.begin(), std::plus<>(), 5);
    HPX_TEST(result == expected);

    hpx::exclusive_scan(policy, v.begin(), v.end(), result.begin(), 5);
    std::exclusive_scan(v.begin(), v.end(), expected.begin(), 5);
    HPX_TEST(result == expected);

    auto twice = [](int x) { return 2 * x; };
    hpx::transform_inclusive_scan(
        policy, v.begin(), v.end(), result.begin(), std::plus<>(), twice);
    std::transform_inclusive_scan(
        v.begin(), v.end(), expected.begin(), std::plus<>(), twice);
    HPX_TEST(result == expected);

    hpx::transform_exclusive_scan(
        policy, v.begin(), v.end(), result.begin(), 5, std::plus<>(), twice);
    std::transform_exclusive_scan(
        v.begin(), v.end(), expected.begin(), 5, std::plus<>(), twice);
    HPX_TEST(result == expected);

    auto is_odd = [](int x) { return x % 2 != 0; };
    std::vector<int> copied(num_elements);
    auto const last =
        hpx::copy_if(policy, v.begin(), v.end(), copied.begin(), is_odd);
    copied.erase(last, copied.end());
    std::vector<int> copied_expected;
    std::copy_if(
        v.begin(), v.end(), std::back_inserter(copied_expected), is_odd);
    HPX_TEST(copied == copied_expected);
}

int hpx_main()
{
    using hpx::execution::par;
    using hpx::execution::experimental::auto_chunk_size;
    using hpx::execution::experimental::persistent_auto_chunk_size;

    test_scans(par.with(auto_chunk_size()));
    test_scans(par.with(persistent_auto_chunk_size()));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
