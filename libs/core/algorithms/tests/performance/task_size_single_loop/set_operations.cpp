//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/algorithm.hpp>

#include <cstddef>
#include <vector>

#include "loops.hpp"

namespace single_loop {

    std::vector<loop> set_operation_loops()
    {
        constexpr traits properties{.reads = input::sorted_halves};
        return {
            make_loop("set_union", properties,
                [](auto const& policy, data& d) {
                    auto const middle = d.b.begin() +
                        static_cast<std::ptrdiff_t>(d.b.size() / 2);
                    hpx::set_union(policy, d.b.begin(), middle, middle,
                        d.b.end(), d.c.begin());
                }),
            make_loop("set_intersection", properties,
                [](auto const& policy, data& d) {
                    auto const middle = d.b.begin() +
                        static_cast<std::ptrdiff_t>(d.b.size() / 2);
                    hpx::set_intersection(policy, d.b.begin(), middle, middle,
                        d.b.end(), d.c.begin());
                }),
            make_loop("set_difference", properties,
                [](auto const& policy, data& d) {
                    auto const middle = d.b.begin() +
                        static_cast<std::ptrdiff_t>(d.b.size() / 2);
                    hpx::set_difference(policy, d.b.begin(), middle, middle,
                        d.b.end(), d.c.begin());
                }),
            make_loop("set_symmetric_difference", properties,
                [](auto const& policy, data& d) {
                    auto const middle = d.b.begin() +
                        static_cast<std::ptrdiff_t>(d.b.size() / 2);
                    hpx::set_symmetric_difference(policy, d.b.begin(), middle,
                        middle, d.b.end(), d.c.begin());
                }),
            // (an iteration is an element of the first range)
            make_loop("includes",
                {.reads = input::sorted_halves, .elements_per_iteration = 2},
                [](auto const& policy, data& d) {
                    auto const middle = d.b.begin() +
                        static_cast<std::ptrdiff_t>(d.b.size() / 2);
                    bool const volatile included = hpx::includes(policy,
                        d.b.begin(), middle, d.some_b.begin(), d.some_b.end());
                    (void) included;
                }),
        };
    }
}    // namespace single_loop
