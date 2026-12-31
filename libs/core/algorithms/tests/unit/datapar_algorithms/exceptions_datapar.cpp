//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Exceptions thrown by the predicates of the algorithms that look at one element
// at a time (see exceptions_datapar_tests.hpp).

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include "exceptions_datapar_tests.hpp"

template <typename Policy>
void test_policy(Policy const& policy)
{
    test_algorithm<is_small>(
        "count_if", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::count_if(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_large>(
        "find_if", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::find_if(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_small>(
        "find_if_not", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::find_if_not(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_large>(
        "find_last_if", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::find_last_if(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_small>(
        "find_last_if_not", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::find_last_if_not(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_small>(
        "all_of", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::all_of(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_large>(
        "any_of", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::any_of(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_large>(
        "none_of", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::none_of(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_small>(
        "is_partitioned", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::is_partitioned(p, r.begin(), r.end(), f));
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
