//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>
#include <hpx/functional.hpp>
#include <hpx/numeric.hpp>

#include <functional>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> scan_loops()
    {
        return {make_loop("transform_inclusive_scan", {},
                    [](auto const& policy, data& d) {
                        hpx::transform_inclusive_scan(policy, d.a.begin(),
                            d.a.end(), d.c.begin(), std::plus<>(),
                            std::negate<>());
                    }),
            make_loop("transform_exclusive_scan", {},
                [](auto const& policy, data& d) {
                    hpx::transform_exclusive_scan(policy, d.a.begin(),
                        d.a.end(), d.c.begin(), 0.0, std::plus<>(),
                        std::negate<>());
                })};
    }
}    // namespace single_loop
