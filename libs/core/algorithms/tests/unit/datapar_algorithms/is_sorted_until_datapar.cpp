//  Copyright (c) 2026 Ishaan400
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/datapar.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <list>
#include <numeric>
#include <utility>
#include <vector>

// the result of hpx::is_sorted_until as a position, compared with std's
template <typename Policy, typename Iter, typename... Comp>
void test_position(Policy policy, Iter first, Iter last, Comp... comp)
{
    auto const expected = std::is_sorted_until(first, last, comp...);
    HPX_TEST(hpx::is_sorted_until(policy, first, last, comp...) == expected);
    HPX_TEST(
        hpx::ranges::is_sorted_until(policy, first, last, comp...) == expected);
}

template <typename Policy>
void test_contiguous_ranges(Policy policy)
{
    std::size_t const sizes[] = {0, 1, 2, 3, 7, 8, 9, 31, 32, 33};
    for (std::size_t size : sizes)
    {
        std::vector<int> values(size);
        std::iota(values.begin(), values.end(), 0);
        test_position(policy, values.begin(), values.end());

        for (std::size_t pos = 1; pos < size; ++pos)
        {
            values[pos] = -1;
            test_position(policy, values.begin(), values.end());
            values[pos] = static_cast<int>(pos);
        }
    }

    // a second inversion after the first one doesn't change the result
    std::vector<int> large(10007);
    std::iota(large.begin(), large.end(), 0);
    std::size_t const positions[] = {1, 7, 8, 9, 31, 32, 33, 4096, 10006};
    for (std::size_t pos : positions)
    {
        large[pos] = -1;
        test_position(policy, large.begin(), large.end());
        if (pos + 5 < large.size())
        {
            large[pos + 5] = -2;
            test_position(policy, large.begin(), large.end());
            large[pos + 5] = static_cast<int>(pos + 5);
        }
        large[pos] = static_cast<int>(pos);
    }
    std::vector<int> const const_values = large;
    test_position(policy, const_values.begin(), const_values.end());

    std::vector<int> descending(10007);
    std::iota(descending.rbegin(), descending.rend(), 0);
    test_position(
        policy, descending.begin(), descending.end(), std::greater<int>{});
    descending[4096] = 10008;
    test_position(
        policy, descending.begin(), descending.end(), std::greater<int>{});

    // a NaN compares false with everything, so it never ends the range
    std::vector<float> floating_packs(10007);
    std::iota(floating_packs.begin(), floating_packs.end(), 0.0f);
    floating_packs[4096] = std::numeric_limits<float>::quiet_NaN();
    test_position(policy, floating_packs.begin(), floating_packs.end());
    floating_packs[4096] = -1.0f;
    test_position(policy, floating_packs.begin(), floating_packs.end());
}

template <typename Policy>
void test_scalar_fallbacks(Policy policy)
{
    std::list<int> values{1, 2, 3, 4};
    test_position(policy, values.begin(), values.end());
    values.push_back(0);
    test_position(policy, values.begin(), values.end());

    std::vector<int> magnitudes{-1, 2, -3, 4};
    auto magnitude_less = [](int a, int b) {
        return std::abs(a) < std::abs(b);
    };
    test_position(policy, magnitudes.begin(), magnitudes.end(), magnitude_less);
    magnitudes[2] = -1;
    test_position(policy, magnitudes.begin(), magnitudes.end(), magnitude_less);

    std::vector<std::pair<int, int>> projected{{0, 1}, {0, 2}, {0, 3}};
    auto second = [](auto const& value) { return value.second; };
    projected[2].second = 0;
    HPX_TEST(
        hpx::ranges::is_sorted_until(policy, projected.begin(), projected.end(),
            std::less<>{}, second) == std::next(projected.begin(), 2));
}

template <typename Policy>
void test_partition_boundary(Policy base_policy)
{
    constexpr std::size_t chunk_size = 32;
    auto policy = base_policy.with(
        hpx::execution::experimental::static_chunk_size(chunk_size),
        hpx::execution::experimental::num_cores(4));

    std::vector<int> values(4 * chunk_size);
    std::iota(values.begin(), values.end(), 0);
    test_position(policy, values.begin(), values.end());

    // the first element out of order is the first element of a part, the
    // inversion is between the last element of the part before it and it
    for (std::size_t part = 1; part != 4; ++part)
    {
        values[part * chunk_size] = -1;
        test_position(policy, values.begin(), values.end());
        values[part * chunk_size] = static_cast<int>(part * chunk_size);
    }

    // an inversion in a later part doesn't win over one in an earlier part
    values[2 * chunk_size + 3] = -1;
    values[chunk_size + 5] = -1;
    test_position(policy, values.begin(), values.end());
}

int hpx_main(hpx::program_options::variables_map&)
{
    test_contiguous_ranges(hpx::execution::simd);
    test_contiguous_ranges(hpx::execution::par_simd);
    test_scalar_fallbacks(hpx::execution::simd);
    test_scalar_fallbacks(hpx::execution::par_simd);
    test_partition_boundary(hpx::execution::par_simd);

    // seq and par run the kernel for the comparisons it knows
    test_contiguous_ranges(hpx::execution::seq);
    test_contiguous_ranges(hpx::execution::par);
    test_scalar_fallbacks(hpx::execution::seq);
    test_scalar_fallbacks(hpx::execution::par);
    test_partition_boundary(hpx::execution::par);

    std::vector<int> values(10007);
    std::iota(values.begin(), values.end(), 0);
    values[4096] = -1;
    HPX_TEST(
        hpx::is_sorted_until(hpx::execution::par_simd(hpx::execution::task),
            values.begin(), values.end())
            .get() == std::next(values.begin(), 4096));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init(hpx_main, argc, argv);
    return hpx::util::report_errors();
}
