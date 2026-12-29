//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> replace_loops()
    {
        return {make_loop("replace", {.by_default = true},
                    [](auto const& policy, data& d) {
                        hpx::replace(
                            policy, d.a.begin(), d.a.end(), -1.0, -2.0);
                    }),
            make_loop("replace_coin",
                {.by_default = true,
                    .reads = input::coin,
                    .changes_input = true},
                [](auto const& policy, data& d) {
                    hpx::replace(
                        policy, d.coin.begin(), d.coin.end(), 1.0, 2.0);
                })};
    }
}    // namespace single_loop
