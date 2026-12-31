//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> remove_loops()
    {
        return {make_loop("remove", {.by_default = true},
                    [](auto const& policy, data& d) {
                        bool const volatile end =
                            hpx::remove(policy, d.a.begin(), d.a.end(), -1.0) ==
                            d.a.end();
                        (void) end;
                    }),
            make_loop("remove_coin",
                {.by_default = true,
                    .reads = input::coin,
                    .changes_input = true},
                [](auto const& policy, data& d) {
                    bool const volatile end =
                        hpx::remove(policy, d.coin.begin(), d.coin.end(),
                            1.0) == d.coin.end();
                    (void) end;
                }),
            make_loop("remove_scalar", {},
                [](auto const& policy, data& d) {
                    bool const volatile r =
                        hpx::remove_if(policy, d.a.begin(), d.a.end(),
                            [](double x) { return x == -1.0; }) == d.a.end();
                    (void) r;
                }),
            make_loop("remove_coin_scalar",
                {.reads = input::coin, .changes_input = true},
                [](auto const& policy, data& d) {
                    bool const volatile r =
                        hpx::remove_if(policy, d.coin.begin(), d.coin.end(),
                            [](double x) { return x == 1.0; }) == d.coin.end();
                    (void) r;
                })};
    }
}    // namespace single_loop
