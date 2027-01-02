//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The algorithms called by datapar_cuda.cpp and datapar_cuda_algorithms.cu.

#pragma once

#include <hpx/algorithm.hpp>
#include <hpx/execution.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <numeric>
#include <vector>

struct twice
{
    template <typename T>
    T operator()(T const& v) const
    {
        return v + v;
    }
};

template <typename T, typename ExPolicy>
void test_algorithms(ExPolicy const& policy)
{
    constexpr std::size_t count = 10007;

    std::vector<T> a(count);
    std::iota(a.begin(), a.end(), T(1));
    std::vector<T> expected(count);
    std::transform(a.begin(), a.end(), expected.begin(), twice());

    std::vector<T> b(count);
    hpx::transform(policy, a.begin(), a.end(), b.begin(), twice());
    HPX_TEST(b == expected);

    HPX_TEST_EQ(hpx::reduce(policy, a.begin(), a.end(), T(0)),
        std::accumulate(a.begin(), a.end(), T(0)));
    HPX_TEST(hpx::find(policy, a.begin(), a.end(), a[9000]) ==
        std::next(a.begin(), 9000));
    HPX_TEST(
        hpx::max_element(policy, a.begin(), a.end()) == std::prev(a.end()));

    std::reverse(b.begin(), b.end());
    hpx::sort(policy, b.begin(), b.end());
    HPX_TEST(b == expected);

    hpx::replace(policy, b.begin(), b.end(), b[10], T(0));
    HPX_TEST_EQ(b[10], T(0));
    HPX_TEST_EQ(hpx::count(policy, b.begin(), b.end(), T(0)), 1);
}

template <typename T>
void test_policies()
{
    test_algorithms<T>(hpx::execution::seq);
    test_algorithms<T>(hpx::execution::par);
    test_algorithms<T>(hpx::execution::simd);
    test_algorithms<T>(hpx::execution::par_simd);
}
