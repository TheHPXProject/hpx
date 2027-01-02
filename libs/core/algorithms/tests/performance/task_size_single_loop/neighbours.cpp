//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The algorithms that compare an element with another one of the range: with
// comparisons that never end the loop early.

#include <hpx/algorithm.hpp>

#include <algorithm>
#include <functional>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> neighbours_loops()
    {
        // (random doubles have no equal neighbours)
        return {make_loop("adjacent_find", {},
                    [](auto const& policy, data& d) {
                        bool const volatile found =
                            hpx::adjacent_find(
                                policy, d.a.begin(), d.a.end()) != d.a.end();
                        (void) found;
                    }),
            make_loop("is_sorted", {.reads = input::ones},
                [](auto const& policy, data& d) {
                    bool const volatile sorted =
                        hpx::is_sorted(policy, d.ones.begin(), d.ones.end());
                    (void) sorted;
                }),
            make_loop("is_sorted_scalar", {.reads = input::ones},
                [](auto const& policy, data& d) {
                    bool const volatile sorted =
                        hpx::is_sorted(policy, d.ones.begin(), d.ones.end(),
                            [](double x, double y) { return x < y; });
                    (void) sorted;
                }),
            make_loop("is_sorted_until", {.reads = input::ones},
                [](auto const& policy, data& d) {
                    bool const volatile sorted =
                        hpx::is_sorted_until(policy, d.ones.begin(),
                            d.ones.end()) == d.ones.end();
                    (void) sorted;
                }),
            make_loop("is_sorted_until_scalar", {.reads = input::ones},
                [](auto const& policy, data& d) {
                    bool const volatile sorted =
                        hpx::is_sorted_until(policy, d.ones.begin(),
                            d.ones.end(), [](double x, double y) {
                                return x < y;
                            }) == d.ones.end();
                    (void) sorted;
                }),
            make_loop("is_heap", {.reads = input::ones},
                [](auto const& policy, data& d) {
                    bool const volatile heap =
                        hpx::is_heap(policy, d.ones.begin(), d.ones.end());
                    (void) heap;
                }),
            // (an iteration is one of the nodes that have children; copying
            // the elements takes little time compared to making the heap)
            make_loop("make_heap", {.elements_per_iteration = 2},
                [](auto const& policy, data& d) {
                    std::copy(d.a.begin(), d.a.end(), d.c.begin());
                    hpx::make_heap(policy, d.c.begin(), d.c.end());
                })};
    }
}    // namespace single_loop
