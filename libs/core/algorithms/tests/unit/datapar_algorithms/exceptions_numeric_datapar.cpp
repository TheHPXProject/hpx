//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Exceptions thrown by the functions given to reductions, scans and transform
// (see exceptions_datapar_tests.hpp).

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/numeric.hpp>

#include <functional>
#include <vector>

#include "exceptions_datapar_tests.hpp"

template <typename Policy>
void test_policy(Policy const& policy)
{
    test_algorithm<sum_of>(
        "reduce", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::reduce(p, r.begin(), r.end(), 0, f));
        });
    test_algorithm<next_value>(
        "transform_reduce", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::transform_reduce(
                p, r.begin(), r.end(), 0, std::plus<>(), f));
        });
    test_algorithm<sum_of>("transform_reduce (two ranges)", policy,
        [](auto const& p, auto const& r, auto f) {
            finish(hpx::transform_reduce(
                p, r.begin(), r.end(), r.begin(), 0, std::plus<>(), f));
        });
    test_algorithm<next_value>(
        "transform", policy, [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::transform(p, r.begin(), r.end(), out.begin(), f));
        });
    test_algorithm<sum_of>("transform (two ranges)", policy,
        [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::transform(
                p, r.begin(), r.end(), r.begin(), out.begin(), f));
        });
    test_algorithm<sum_of>("ranges::transform (two ranges)", policy,
        [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::ranges::transform(
                p, r.begin(), r.end(), r.begin(), r.end(), out.begin(), f));
        });
    test_algorithm<sum_of>(
        "inclusive_scan", policy, [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(
                hpx::inclusive_scan(p, r.begin(), r.end(), out.begin(), f, 0));
        });
    test_algorithm<sum_of>(
        "exclusive_scan", policy, [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(
                hpx::exclusive_scan(p, r.begin(), r.end(), out.begin(), 0, f));
        });
    test_algorithm<next_value>("transform_inclusive_scan", policy,
        [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::transform_inclusive_scan(
                p, r.begin(), r.end(), out.begin(), std::plus<>(), f, 0));
        });
    test_algorithm<next_value>("transform_inclusive_scan (no init)", policy,
        [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::transform_inclusive_scan(
                p, r.begin(), r.end(), out.begin(), std::plus<>(), f));
        });
    test_algorithm<next_value>("transform_exclusive_scan", policy,
        [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::transform_exclusive_scan(
                p, r.begin(), r.end(), out.begin(), 0, std::plus<>(), f));
        });
    test_algorithm<sum_of>("adjacent_difference", policy,
        [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::adjacent_difference(
                p, r.begin(), r.end(), out.begin(), f));
        });
}

int hpx_main()
{
    test_policies([](auto const& policy) { test_policy(policy); });

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
