//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> lexicographical_compare_loops()
    {
        return {make_loop("lexicographical_compare", {},
                    [](auto const& policy, data& d) {
                        bool const volatile r = hpx::lexicographical_compare(
                            policy, d.a.begin(), d.a.end(), d.values_a.begin(),
                            d.values_a.end());
                        (void) r;
                    }),
            make_loop("lexicographical_compare_scalar", {},
                [](auto const& policy, data& d) {
                    bool const volatile r =
                        hpx::lexicographical_compare(policy, d.a.begin(),
                            d.a.end(), d.values_a.begin(), d.values_a.end(),
                            [](double x, double y) { return x < y; });
                    (void) r;
                })};
    }
}    // namespace single_loop
