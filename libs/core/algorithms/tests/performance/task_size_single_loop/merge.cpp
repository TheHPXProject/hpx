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

    std::vector<loop> merge_loops()
    {
        return {make_loop("merge",
            {.by_default = true, .reads = input::sorted_halves},
            [](auto const& policy, data& d) {
                auto const half = static_cast<std::ptrdiff_t>(d.b.size() / 2);
                hpx::merge(policy, d.b.begin(), d.b.begin() + half,
                    d.b.begin() + half, d.b.end(), d.c.begin());
            })};
    }
}    // namespace single_loop
