//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> reverse_loops()
    {
        return {make_loop("reverse", {.elements_per_iteration = 2},
                    [](auto const& policy, data& d) {
                        hpx::reverse(policy, d.c.begin(), d.c.end());
                    }),
            make_loop("reverse_scalar", {.elements_per_iteration = 2},
                [](auto const& policy, data& d) {
                    hpx::reverse(policy, d.boxed_c.begin(), d.boxed_c.end());
                }),
            make_loop("reverse_copy", {}, [](auto const& policy, data& d) {
                hpx::reverse_copy(policy, d.a.begin(), d.a.end(), d.c.begin());
            })};
    }
}    // namespace single_loop
