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

    std::vector<loop> reduce_loops()
    {
        return {make_loop("reduce_plus", {.by_default = true},
                    [](auto const& policy, data& d) {
                        double const volatile sum = hpx::reduce(
                            policy, d.a.begin(), d.a.end(), 0.0, std::plus<>());
                        (void) sum;
                    }),
            make_loop(
                "reduce_deterministic", {}, [](auto const& policy, data& d) {
                    double const volatile sum =
                        hpx::experimental::reduce_deterministic(
                            policy, d.a.begin(), d.a.end(), 0.0, std::plus<>());
                    (void) sum;
                })};
    }
}    // namespace single_loop
