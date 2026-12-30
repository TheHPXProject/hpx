//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> find_loops()
    {
        return {make_loop("find", {.by_default = true},
                    [](auto const& policy, data& d) {
                        bool const volatile found =
                            hpx::find(policy, d.a.begin(), d.a.end(), -1.0) !=
                            d.a.end();
                        (void) found;
                    }),
            make_loop("find_last", {},
                [](auto const& policy, data& d) {
                    bool const volatile found =
                        hpx::find_last(policy, d.a.begin(), d.a.end(), -1.0) !=
                        d.a.end();
                    (void) found;
                }),
            make_loop("find_last_scalar", {}, [](auto const& policy, data& d) {
                bool const volatile found =
                    hpx::find_last(policy, d.boxed_c.begin(), d.boxed_c.end(),
                        boxed{-1.0}) != d.boxed_c.end();
                (void) found;
            })};
    }
}    // namespace single_loop
