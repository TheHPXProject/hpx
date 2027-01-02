//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/functional.hpp>

#include <functional>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> copy_if_loops()
    {
        return {make_loop("copy_if", {},
                    [](auto const& policy, data& d) {
                        hpx::copy_if(policy, d.a.begin(), d.a.end(),
                            d.c.begin(),
                            hpx::bind_back(std::greater_equal<>(), 0.0));
                    }),
            make_loop("copy_if_coin", {.reads = input::coin},
                [](auto const& policy, data& d) {
                    hpx::copy_if(policy, d.coin.begin(), d.coin.end(),
                        d.c.begin(), hpx::bind_back(std::equal_to<>(), 1.0));
                })};
    }
}    // namespace single_loop
