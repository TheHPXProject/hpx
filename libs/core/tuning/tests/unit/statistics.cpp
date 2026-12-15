//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/tuning.hpp>

#include <hpx/hpx_main.hpp>

#include <cstddef>
#include <vector>

void test_empty()
{
    hpx::tuning::summary const s = hpx::tuning::summarize({});
    HPX_TEST_EQ(s.count, std::size_t(0));
    HPX_TEST_EQ(s.median, 0.0);
    HPX_TEST_EQ(s.max, 0.0);
}

void test_single()
{
    hpx::tuning::summary const s = hpx::tuning::summarize({3.0});
    HPX_TEST_EQ(s.count, std::size_t(1));
    HPX_TEST_EQ(s.min, 3.0);
    HPX_TEST_EQ(s.q1, 3.0);
    HPX_TEST_EQ(s.median, 3.0);
    HPX_TEST_EQ(s.p90, 3.0);
    HPX_TEST_EQ(s.max, 3.0);
}

void test_quantiles()
{
    // unsorted on purpose; 1 to 5: quartiles 2 and 4, median 3, p90 4.6
    hpx::tuning::summary const s = hpx::tuning::summarize({5, 1, 4, 2, 3});
    HPX_TEST_EQ(s.count, std::size_t(5));
    HPX_TEST_EQ(s.min, 1.0);
    HPX_TEST_EQ(s.q1, 2.0);
    HPX_TEST_EQ(s.median, 3.0);
    HPX_TEST_EQ(s.q3, 4.0);
    HPX_TEST_LT(s.p90 - 4.6, 1e-9);
    HPX_TEST_LT(4.6 - s.p90, 1e-9);
    HPX_TEST_EQ(s.max, 5.0);

    // an even count interpolates the median
    HPX_TEST_EQ(hpx::tuning::summarize({1, 2, 3, 4}).median, 2.5);
}

// the one-sided rank test: clearly larger values give a small p, the same
// values or smaller ones a large p, an empty series 1
void test_rank_test()
{
    std::vector<double> a, b;
    for (int i = 0; i != 21; ++i)
    {
        a.push_back(10.0 + 0.1 * i);
        b.push_back(10.5 + 0.1 * i);
    }
    double const larger = hpx::tuning::rank_test_larger_p(a, b);
    HPX_TEST_LT(larger, 0.05);
    HPX_TEST_LT(0.95, hpx::tuning::rank_test_larger_p(b, a));
    HPX_TEST_LT(0.4, hpx::tuning::rank_test_larger_p(a, a));
    HPX_TEST_EQ(hpx::tuning::rank_test_larger_p({}, b), 1.0);
    HPX_TEST_EQ(hpx::tuning::rank_test_larger_p({1.0, 1.0}, {1.0, 1.0}), 1.0);

    // completely separated: U = n1 n2, p about 1.6e-8 for 21 against 21
    std::vector<double> c(b);
    for (double& v : c)
        v += 100.0;
    HPX_TEST_LT(hpx::tuning::rank_test_larger_p(a, c), 1e-6);
}

int main()
{
    test_rank_test();
    test_empty();
    test_single();
    test_quantiles();
    return hpx::util::report_errors();
}
