//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <cstddef>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> rotate_loops()
    {
        return {make_loop("rotate", {.elements_per_iteration = 0},
                    [](auto const& policy, data& d) {
                        hpx::rotate(policy, d.c.begin(),
                            d.c.begin() +
                                static_cast<std::ptrdiff_t>(d.c.size() / 3),
                            d.c.end());
                    }),
            make_loop("rotate_copy", {},
                [](auto const& policy, data& d) {
                    hpx::rotate_copy(policy, d.a.begin(),
                        d.a.begin() +
                            static_cast<std::ptrdiff_t>(d.a.size() / 3),
                        d.a.end(), d.c.begin());
                }),
            make_loop("shift_left", {.elements_per_iteration = 0},
                [](auto const& policy, data& d) {
                    hpx::shift_left(policy, d.c.begin(), d.c.end(),
                        static_cast<std::ptrdiff_t>(d.c.size() / 3));
                })};
    }
}    // namespace single_loop
