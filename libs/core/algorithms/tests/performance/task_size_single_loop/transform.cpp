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

    std::vector<loop> transform_loops()
    {
        return {make_loop("transform_plus", {.by_default = true},
                    [](auto const& policy, data& d) {
                        hpx::transform(policy, d.a.begin(), d.a.end(),
                            d.b.begin(), d.c.begin(), std::plus<>());
                    }),
            make_loop("transform", {}, [](auto const& policy, data& d) {
                hpx::transform(policy, d.a.begin(), d.a.end(), d.c.begin(),
                    std::negate<>());
            })};
    }
}    // namespace single_loop
