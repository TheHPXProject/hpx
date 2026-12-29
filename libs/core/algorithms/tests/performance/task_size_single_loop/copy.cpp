//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> copy_loops()
    {
        return {make_loop("copy", {.by_default = true},
                    [](auto const& policy, data& d) {
                        hpx::copy(policy, d.a.begin(), d.a.end(), d.c.begin());
                    }),
            make_loop("copy_n", {},
                [](auto const& policy, data& d) {
                    hpx::copy_n(policy, d.a.begin(), d.a.size(), d.c.begin());
                }),
            make_loop("move", {}, [](auto const& policy, data& d) {
                hpx::move(policy, d.a.begin(), d.a.end(), d.c.begin());
            })};
    }
}    // namespace single_loop
