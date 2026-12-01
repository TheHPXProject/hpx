//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks the kinds of cores of topology: there is at least one kind; every
// processing unit has a kind below their number, and that kind has
// processing units; the processing units of all kinds together are at most
// those of the machine; the ranks by efficiency are either all unknown (-1)
// or 0 to the number of kinds - 1 in the order of the kinds. A kind or a
// processing unit that doesn't exist has no processing units, or kind 0.

#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#include <iostream>
#include <vector>

int main()
{
    auto const& topo = hpx::threads::create_topology();

    std::size_t const kinds = topo.get_number_of_core_kinds();
    std::size_t const pus = topo.get_number_of_pus();
    HPX_TEST_LTE(std::size_t(1), kinds);

    std::size_t all_pus = 0;
    bool const ranked = topo.get_core_kind_info(0).efficiency != -1;
    for (std::size_t kind = 0; kind != kinds; ++kind)
    {
        hpx::threads::core_kind const info = topo.get_core_kind_info(kind);
        std::cout << "kind " << info.index << ": " << info.pus
                  << " processing units, efficiency " << info.efficiency;
        for (auto const& [name, value] : info.infos)
        {
            std::cout << ", " << name << " = " << value;
        }
        std::cout << "\n";

        HPX_TEST_EQ(info.index, kind);
        HPX_TEST_LT(std::size_t(0), info.pus);
        HPX_TEST_EQ(info.efficiency, ranked ? static_cast<int>(kind) : -1);
        all_pus += info.pus;
    }
    HPX_TEST_LTE(all_pus, pus);

    // every processing unit's kind exists and has processing units
    std::vector<std::size_t> counted(kinds, 0);
    for (std::size_t pu = 0; pu != pus; ++pu)
    {
        std::size_t const kind = topo.get_core_kind(pu);
        HPX_TEST_LT(kind, kinds);
        if (kind < kinds)
        {
            ++counted[kind];
        }
    }
    // a processing unit outside every kind hwloc knows counts as kind 0,
    // so kind 0 is bounded by its own processing units only if the kinds
    // cover all of them
    for (std::size_t kind = 0; kind != kinds; ++kind)
    {
        if (kind != 0 || all_pus == pus)
        {
            HPX_TEST_LTE(counted[kind], topo.get_core_kind_info(kind).pus);
        }
    }

    // no such kind, no such processing unit
    HPX_TEST_EQ(topo.get_core_kind_info(kinds).pus, std::size_t(0));
    HPX_TEST_EQ(topo.get_core_kind(pus + 1), std::size_t(0));

    return hpx::util::report_errors();
}
