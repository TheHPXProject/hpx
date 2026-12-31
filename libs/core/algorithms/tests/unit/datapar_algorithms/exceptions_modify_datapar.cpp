//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Exceptions thrown by the predicates of the algorithms that write the elements
// or copies of them (see exceptions_datapar_tests.hpp).

#include <hpx/algorithm.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <deque>
#include <vector>

#include "exceptions_datapar_tests.hpp"

template <typename Policy>
void test_policy(Policy const& policy)
{
    test_algorithm<is_large>(
        "remove_if", policy, [](auto const& p, auto const& r, auto f) {
            auto copy = r;
            finish(hpx::remove_if(p, copy.begin(), copy.end(), f));
        });
    test_algorithm<is_small>(
        "replace_if", policy, [](auto const& p, auto const& r, auto f) {
            auto copy = r;
            finish(hpx::ranges::replace_if(p, copy.begin(), copy.end(), f, 5));
        });
    test_algorithm<is_small>(
        "copy_if", policy, [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::copy_if(p, r.begin(), r.end(), out.begin(), f));
        });
    test_algorithm<is_small>(
        "remove_copy_if", policy, [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(hpx::remove_copy_if(p, r.begin(), r.end(), out.begin(), f));
        });
    test_algorithm<is_small>(
        "replace_copy_if", policy, [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            finish(
                hpx::replace_copy_if(p, r.begin(), r.end(), out.begin(), f, 5));
        });

    // the parallel algorithm counts the elements of its parts first, unless it
    // has a single part
    bool takes_packs = false;
    if constexpr (hpx::is_parallel_execution_policy_v<Policy>)
    {
        std::vector<int> const values(10000, 1);
        outcome_of([&] {
            finish(hpx::count_if(policy, values.begin(), values.end(),
                hpx::simd_safe(is_small{false})));
        });
        takes_packs = called_with_packs;
    }

    test_algorithm<is_small>(
        "partition_copy", policy,
        [](auto const& p, auto const& r, auto f) {
            std::vector<int> out(r.size());
            std::vector<int> rest(r.size());
            finish(hpx::partition_copy(
                p, r.begin(), r.end(), out.begin(), rest.begin(), f));
        },
        takes_packs);
    test_algorithm<is_small>(
        "partition_copy (deque)", policy,
        [](auto const& p, auto const& r, auto f) {
            std::deque<int> out(r.size());
            std::deque<int> rest(r.size());
            finish(hpx::partition_copy(
                p, r.begin(), r.end(), out.begin(), rest.begin(), f));
        },
        takes_packs);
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
