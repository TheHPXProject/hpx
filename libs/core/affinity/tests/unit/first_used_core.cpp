//  Copyright (c) 2027 Sachin Durairaj
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// All distributions have to use every PU of the cores given to them, also if
// these don't start with the first core or continue with it after the last one.
// This runs on cores with 1, 2, 2, and 2 PUs.

#include <hpx/modules/affinity.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#include <set>
#include <string>
#include <vector>

void test_distribution(std::string const& distribution,
    std::size_t const used_cores, std::size_t const max_cores,
    std::set<std::size_t> const& expected)
{
    std::vector<hpx::threads::mask_type> masks;
    std::vector<std::size_t> pu_nums;

    hpx::threads::parse_affinity_options(distribution, masks, used_cores,
        max_cores, expected.size(), pu_nums, false);

    HPX_TEST_EQ(masks.size(), expected.size());

    std::set<std::size_t> pus;
    for (auto const& mask : masks)
    {
        HPX_TEST_EQ(hpx::threads::count(mask), std::size_t{1});
        pus.insert(hpx::threads::find_first(mask));
    }
    HPX_TEST_MSG(pus == expected, distribution);
}

int main()
{
    auto const& topo = hpx::threads::create_topology();
    HPX_TEST_EQ(topo.get_number_of_cores(), std::size_t{4});
    HPX_TEST_EQ(topo.get_number_of_core_pus(0), std::size_t{1});
    HPX_TEST_EQ(topo.get_number_of_core_pus(1), std::size_t{2});

    for (std::string const distribution : {"compact", "scatter", "balanced"})
    {
        // the last three cores
        test_distribution(distribution, 1, 3, {1, 2, 3, 4, 5, 6});

        // the last two cores, then the first two
        test_distribution(distribution, 2, 4, {0, 1, 2, 3, 4, 5, 6});
    }

    return hpx::util::report_errors();
}
