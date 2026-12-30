//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> unique_loops()
    {
        return {make_loop("unique", {.by_default = true},
                    [](auto const& policy, data& d) {
                        bool const volatile end =
                            hpx::unique(policy, d.a.begin(), d.a.end()) ==
                            d.a.end();
                        (void) end;
                    }),
            make_loop("unique_coin",
                {.by_default = true,
                    .reads = input::coin,
                    .changes_input = true},
                [](auto const& policy, data& d) {
                    bool const volatile end =
                        hpx::unique(policy, d.coin.begin(), d.coin.end()) ==
                        d.coin.end();
                    (void) end;
                })};
    }
}    // namespace single_loop
