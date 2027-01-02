//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> mismatch_loops()
    {
        return {make_loop("mismatch", {},
                    [](auto const& policy, data& d) {
                        bool const volatile r =
                            hpx::mismatch(policy, d.a.begin(), d.a.end(),
                                d.values_a.begin())
                                .first == d.a.end();
                        (void) r;
                    }),
            make_loop("mismatch_scalar", {}, [](auto const& policy, data& d) {
                bool const volatile r =
                    hpx::mismatch(policy, d.a.begin(), d.a.end(),
                        d.values_a.begin(),
                        [](double x, double y) { return x == y; })
                        .first == d.a.end();
                (void) r;
            })};
    }
}    // namespace single_loop
