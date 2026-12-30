//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/numeric.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> adjacent_difference_loops()
    {
        return {make_loop("adjacent_difference", {},
                    [](auto const& policy, data& d) {
                        hpx::adjacent_difference(
                            policy, d.a.begin(), d.a.end(), d.c.begin());
                    }),
            make_loop("adjacent_difference_scalar", {},
                [](auto const& policy, data& d) {
                    hpx::adjacent_difference(policy, d.a.begin(), d.a.end(),
                        d.c.begin(), [](double x, double y) { return x - y; });
                })};
    }
}    // namespace single_loop
