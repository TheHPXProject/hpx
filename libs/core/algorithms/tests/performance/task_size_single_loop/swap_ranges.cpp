//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> swap_ranges_loops()
    {
        return {make_loop("swap_ranges", {},
                    [](auto const& policy, data& d) {
                        hpx::swap_ranges(
                            policy, d.c.begin(), d.c.end(), d.rest.begin());
                    }),
            make_loop(
                "swap_ranges_scalar", {}, [](auto const& policy, data& d) {
                    hpx::swap_ranges(policy, d.boxed_c.begin(), d.boxed_c.end(),
                        d.boxed_rest.begin());
                })};
    }
}    // namespace single_loop
