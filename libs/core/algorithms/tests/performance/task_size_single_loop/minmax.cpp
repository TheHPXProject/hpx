//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> minmax_loops()
    {
        return {make_loop("min_element", {.by_default = true},
                    [](auto const& policy, data& d) {
                        double const volatile m =
                            *hpx::min_element(policy, d.a.begin(), d.a.end());
                        (void) m;
                    }),
            make_loop("max_element", {.by_default = true},
                [](auto const& policy, data& d) {
                    double const volatile m =
                        *hpx::max_element(policy, d.a.begin(), d.a.end());
                    (void) m;
                }),
            make_loop("minmax_element", {.by_default = true},
                [](auto const& policy, data& d) {
                    auto const r =
                        hpx::minmax_element(policy, d.a.begin(), d.a.end());
                    double const volatile m = *r.min;
                    (void) m;
                })};
    }
}    // namespace single_loop
