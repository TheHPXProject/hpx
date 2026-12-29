//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> count_loops()
    {
        return {make_loop("count", {.by_default = true},
                    [](auto const& policy, data& d) {
                        auto const volatile k =
                            hpx::count(policy, d.a.begin(), d.a.end(), -1.0);
                        (void) k;
                    }),
            make_loop("count_coin", {.by_default = true, .reads = input::coin},
                [](auto const& policy, data& d) {
                    auto const volatile k =
                        hpx::count(policy, d.coin.begin(), d.coin.end(), 1.0);
                    (void) k;
                }),
            make_loop("count_scalar", {},
                [](auto const& policy, data& d) {
                    auto const volatile k = hpx::count_if(policy, d.a.begin(),
                        d.a.end(), [](double x) { return x == -1.0; });
                    (void) k;
                }),
            make_loop("count_coin_scalar", {.reads = input::coin},
                [](auto const& policy, data& d) {
                    auto const volatile k =
                        hpx::count_if(policy, d.coin.begin(), d.coin.end(),
                            [](double x) { return x == 1.0; });
                    (void) k;
                })};
    }
}    // namespace single_loop
