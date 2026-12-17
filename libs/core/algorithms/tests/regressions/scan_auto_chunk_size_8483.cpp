//  Copyright (c) 2026 LSUDOKO
//  Copyright (c) 2026 TheHPXProject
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
#include <chrono>
#include <cstddef>
#include <functional>
#include <iterator>
#include <numeric>
#include <random>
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

// The other algorithms based on the scan partitioner, on data with many
// duplicates.
template <typename ExPolicy>
void test_other_algorithms(ExPolicy const& policy, std::vector<int> const& c)
{
    auto const odd = [](int v) { return (v & 1) != 0; };

    {
        std::vector<int> expected_true, expected_false;
        std::partition_copy(c.begin(), c.end(),
            std::back_inserter(expected_true),
            std::back_inserter(expected_false), odd);
        std::vector<int> d_true(c.size()), d_false(c.size());
        auto const result = hpx::partition_copy(
            policy, c.begin(), c.end(), d_true.begin(), d_false.begin(), odd);
        d_true.erase(result.first, d_true.end());
        d_false.erase(result.second, d_false.end());
        HPX_TEST(d_true == expected_true);
        HPX_TEST(d_false == expected_false);
    }
    {
        std::vector<int> expected = c;
        expected.erase(
            std::unique(expected.begin(), expected.end()), expected.end());
        std::vector<int> d = c;
        d.erase(hpx::unique(policy, d.begin(), d.end()), d.end());
        HPX_TEST(d == expected);
    }
    {
        std::vector<int> expected;
        std::unique_copy(c.begin(), c.end(), std::back_inserter(expected));
        std::vector<int> d(c.size());
        auto const end =
            hpx::unique_copy(policy, c.begin(), c.end(), d.begin());
        d.erase(end, d.end());
        HPX_TEST(d == expected);
    }
}

int hpx_main()
{
    using hpx::execution::par;
    using hpx::execution::experimental::auto_chunk_size;
    using hpx::execution::experimental::persistent_auto_chunk_size;

    test_scans(par.with(auto_chunk_size()));
    test_scans(par.with(persistent_auto_chunk_size()));

    // short times give many chunks after the timed one
    using std::chrono::microseconds;
    auto const short_times = par.with(auto_chunk_size(microseconds(1), 10));
    auto const short_times_persistent = par.with(
        persistent_auto_chunk_size(microseconds(1), microseconds(1), 10));
    test_scans(short_times);
    test_scans(short_times_persistent);

    // with 1000 elements the timed chunk may cover all of them
    std::mt19937 gen(42);
    std::uniform_int_distribution<int> dist(0, 3);
    for (std::size_t const size : {std::size_t(1000), std::size_t(100003)})
    {
        std::vector<int> c(size);
        std::generate(c.begin(), c.end(), [&] { return dist(gen); });

        test_other_algorithms(par.with(auto_chunk_size()), c);
        test_other_algorithms(par.with(persistent_auto_chunk_size()), c);
        test_other_algorithms(short_times, c);
        test_other_algorithms(short_times_persistent, c);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
