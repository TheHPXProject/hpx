//  Copyright (c) 2026 Aryan K. Gupta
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
#include <limits>
#include <list>
#include <numeric>
#include <utility>
#include <vector>

template <typename Policy>
void test_contiguous_ranges(Policy policy)
{
    for (std::size_t size :
        {0ul, 1ul, 2ul, 3ul, 7ul, 8ul, 9ul, 31ul, 32ul, 33ul})
    {
        std::vector<int> values(size);
        std::iota(values.begin(), values.end(), 0);
        HPX_TEST(hpx::is_sorted(policy, values.begin(), values.end()));
        HPX_TEST(hpx::ranges::is_sorted(policy, values.begin(), values.end()));

        for (std::size_t pos = 1; pos < size; ++pos)
        {
            values[pos] = -1;
            HPX_TEST(!hpx::is_sorted(policy, values.begin(), values.end()));
            values[pos] = static_cast<int>(pos);
        }
    }

    std::vector<int> large(10007);
    std::iota(large.begin(), large.end(), 0);
    for (std::size_t pos :
        {1ul, 7ul, 8ul, 9ul, 31ul, 32ul, 33ul, 4096ul, 10006ul})
    {
        large[pos] = -1;
        HPX_TEST(!hpx::is_sorted(policy, large.begin(), large.end()));
        large[pos] = static_cast<int>(pos);
    }

    std::vector<int> descending(10007);
    std::iota(descending.rbegin(), descending.rend(), 0);
    HPX_TEST(hpx::is_sorted(
        policy, descending.begin(), descending.end(), std::greater<int>{}));
    descending[4096] = 10008;
    HPX_TEST(!hpx::is_sorted(
        policy, descending.begin(), descending.end(), std::greater<int>{}));

    std::vector<float> floating{0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f};
    HPX_TEST(hpx::is_sorted(policy, floating.begin(), floating.end()));
    floating[3] = std::numeric_limits<float>::quiet_NaN();
    HPX_TEST(hpx::is_sorted(policy, floating.begin(), floating.end()));
    floating[3] = -1.0f;
    HPX_TEST(!hpx::is_sorted(policy, floating.begin(), floating.end()));
}

template <typename Policy>
void test_scalar_fallbacks(Policy policy)
{
    std::list<int> values{1, 2, 3, 4};
    HPX_TEST(hpx::is_sorted(policy, values.begin(), values.end()));
    values.push_back(0);
    HPX_TEST(!hpx::is_sorted(policy, values.begin(), values.end()));

    std::vector<int> magnitudes{-1, 2, -3, 4};
    auto magnitude_less = [](int a, int b) {
        return std::abs(a) < std::abs(b);
    };
    HPX_TEST(hpx::is_sorted(
        policy, magnitudes.begin(), magnitudes.end(), magnitude_less));
    magnitudes[2] = -1;
    HPX_TEST(!hpx::is_sorted(
        policy, magnitudes.begin(), magnitudes.end(), magnitude_less));

    std::vector<std::pair<int, int>> projected{{0, 1}, {0, 2}, {0, 3}};
    auto second = [](auto const& value) { return value.second; };
    HPX_TEST(hpx::ranges::is_sorted(
        policy, projected.begin(), projected.end(), std::less<>{}, second));
    projected[2].second = 0;
    HPX_TEST(!hpx::ranges::is_sorted(
        policy, projected.begin(), projected.end(), std::less<>{}, second));
}

int hpx_main(hpx::program_options::variables_map&)
{
    test_contiguous_ranges(hpx::execution::simd);
    test_contiguous_ranges(hpx::execution::par_simd);
    test_scalar_fallbacks(hpx::execution::simd);
    test_scalar_fallbacks(hpx::execution::par_simd);

    std::vector<int> values(10007);
    std::iota(values.begin(), values.end(), 0);
    HPX_TEST(hpx::is_sorted(hpx::execution::par_simd(hpx::execution::task),
        values.begin(), values.end())
            .get());
    values[4096] = -1;
    HPX_TEST(!hpx::is_sorted(hpx::execution::par_simd(hpx::execution::task),
        values.begin(), values.end())
            .get());

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init(hpx_main, argc, argv);
    return hpx::util::report_errors();
}
