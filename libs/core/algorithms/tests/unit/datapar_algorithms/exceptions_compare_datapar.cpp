//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Exceptions thrown by the predicates of the algorithms that compare two elements
// (see exceptions_datapar_tests.hpp).

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <iterator>
#include <vector>

#include "exceptions_datapar_tests.hpp"

template <typename Policy>
void test_policy(Policy const& policy)
{
    test_algorithm<is_same_value>(
        "equal", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::equal(p, r.begin(), r.end(), r.begin(), f));
        });
    test_algorithm<is_same_value>(
        "equal (two ranges)", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::equal(p, r.begin(), r.end(), r.begin(), r.end(), f));
        });
    test_algorithm<is_same_value>(
        "mismatch", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::mismatch(p, r.begin(), r.end(), r.begin(), f));
        });
    test_algorithm<is_same_value>("mismatch (two ranges)", policy,
        [](auto const& p, auto const& r, auto f) {
            finish(hpx::mismatch(p, r.begin(), r.end(), r.begin(), r.end(), f));
        });
    test_algorithm<is_same_value>(
        "starts_with", policy, [](auto const& p, auto const& r, auto f) {
            finish(
                hpx::starts_with(p, r.begin(), r.end(), r.begin(), r.end(), f));
        });
    test_algorithm<is_same_value>(
        "ends_with", policy, [](auto const& p, auto const& r, auto f) {
            finish(
                hpx::ends_with(p, r.begin(), r.end(), r.begin(), r.end(), f));
        });
    test_algorithm<is_other_value>(
        "adjacent_find", policy, [](auto const& p, auto const& r, auto f) {
            finish(hpx::adjacent_find(p, r.begin(), r.end(), f));
        });
    test_algorithm<is_other_value>(
        "search", policy, [](auto const& p, auto const& r, auto f) {
            auto const last = std::next(r.begin(), r.size() < 3 ? 1 : 3);
            finish(hpx::search(p, r.begin(), r.end(), r.begin(), last, f));
        });
    test_algorithm<is_other_value>(
        "find_end", policy, [](auto const& p, auto const& r, auto f) {
            auto const last = std::next(r.begin(), r.size() < 3 ? 1 : 3);
            finish(hpx::find_end(p, r.begin(), r.end(), r.begin(), last, f));
        });
    test_algorithm<is_other_value>(
        "find_first_of", policy, [](auto const& p, auto const& r, auto f) {
            auto const last = std::next(r.begin(), r.size() < 3 ? 1 : 3);
            finish(
                hpx::find_first_of(p, r.begin(), r.end(), r.begin(), last, f));
        });
    test_algorithm<is_same_value>(
        "unique", policy, [](auto const& p, auto const& r, auto f) {
            auto copy = r;
            finish(hpx::unique(p, copy.begin(), copy.end(), f));
        });
    test_algorithm<is_same_value>(
        "unique_copy", policy, [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::unique_copy(p, r.begin(), r.end(), out.begin(), f));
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
