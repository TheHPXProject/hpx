//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The cores that the root locality assigns to the localities of each node

#include <hpx/config.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdint>

int main()
{
    hpx::detail::assigned_cores cores;
    auto const assign = [&](char const* node, std::uint32_t const locality_id,
                            std::uint32_t const count) {
        return cores.assign(node, locality_id, count);
    };

    // one after the other, separately for each node
    HPX_TEST_EQ(assign("a", 0, 8), 0u);
    HPX_TEST_EQ(assign("a", 1, 40), 8u);
    HPX_TEST_EQ(assign("b", 2, 4), 0u);
    HPX_TEST_EQ(assign("a", 3, 2), 48u);

    // a locality that is gone leaves a gap for one that needs as much
    cores.release(1);
    HPX_TEST_EQ(assign("a", 4, 40), 8u);

    // smaller ones share a gap, a larger one doesn't fit
    cores.release(4);
    HPX_TEST_EQ(assign("a", 5, 41), 50u);
    HPX_TEST_EQ(assign("a", 6, 30), 8u);
    HPX_TEST_EQ(assign("a", 7, 11), 91u);
    HPX_TEST_EQ(assign("a", 8, 10), 38u);

    // gaps next to each other are one
    cores.release(6);
    cores.release(8);
    HPX_TEST_EQ(assign("a", 9, 40), 8u);

    // also at the first core, and if nothing is left on the node
    cores.release(0);
    HPX_TEST_EQ(assign("a", 10, 8), 0u);
    cores.release(2);
    HPX_TEST_EQ(assign("b", 11, 4), 0u);

    // releasing twice, or a locality without cores, does nothing
    cores.release(2);
    cores.release(100);
    HPX_TEST_EQ(assign("b", 12, 1), 4u);

    // nor does releasing the invalid id, also if the node has no locality left
    cores.release(11);
    cores.release(12);
    cores.release(hpx::naming::invalid_locality_id);
    HPX_TEST_EQ(assign("b", 13, 4), 0u);

    return hpx::util::report_errors();
}
