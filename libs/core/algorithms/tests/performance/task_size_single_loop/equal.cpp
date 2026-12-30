//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> equal_loops()
    {
        return {make_loop("equal", {.by_default = true},
                    [](auto const& policy, data& d) {
                        bool const volatile same = hpx::equal(
                            policy, d.a.begin(), d.a.end(), d.a.begin());
                        (void) same;
                    }),
            make_loop("equal_char", {.by_default = true},
                [](auto const& policy, data& d) {
                    bool const volatile same = hpx::equal(policy,
                        d.chars_a.begin(), d.chars_a.end(), d.chars_b.begin());
                    (void) same;
                }),
            make_loop("equal_two", {},
                [](auto const& policy, data& d) {
                    bool const volatile r = hpx::equal(
                        policy, d.a.begin(), d.a.end(), d.values_a.begin());
                    (void) r;
                }),
            make_loop("equal_two_scalar", {}, [](auto const& policy, data& d) {
                bool const volatile r = hpx::equal(policy, d.a.begin(),
                    d.a.end(), d.values_a.begin(),
                    [](double x, double y) { return x == y; });
                (void) r;
            })};
    }
}    // namespace single_loop
