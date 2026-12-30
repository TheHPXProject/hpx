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

    std::vector<loop> all_any_none_loops()
    {
        return {make_loop("all_of", {},
                    [](auto const& policy, data& d) {
                        bool const volatile all =
                            hpx::all_of(policy, d.a.begin(), d.a.end(),
                                hpx::bind_back(std::greater_equal<>(), 0.0));
                        (void) all;
                    }),
            make_loop("any_of", {},
                [](auto const& policy, data& d) {
                    bool const volatile any = hpx::any_of(policy, d.a.begin(),
                        d.a.end(), hpx::bind_back(std::less<>(), 0.0));
                    (void) any;
                }),
            make_loop("none_of", {}, [](auto const& policy, data& d) {
                bool const volatile none = hpx::none_of(policy, d.a.begin(),
                    d.a.end(), hpx::bind_back(std::less<>(), 0.0));
                (void) none;
            })};
    }
}    // namespace single_loop
