//  Copyright (c) 2027 Sachin Durairaj
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// scatter and balanced have to use every PU of the cores given to them, also if
// these don't start with the first core. This runs on cores with 1, 2, 2, and 2
// PUs and leaves out the first one.

#include <hpx/modules/affinity.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#include <set>
#include <string>
#include <vector>

void test_distribution(std::string const& distribution)
{
    auto const& topo = hpx::threads::create_topology();

    for (std::size_t num_threads = 1; num_threads <= 6; ++num_threads)
    {
        std::vector<hpx::threads::mask_type> masks;
        std::vector<std::size_t> pu_nums;

        hpx::threads::parse_affinity_options(
            distribution, masks, 1, 3, num_threads, pu_nums, false);

        HPX_TEST_EQ(masks.size(), num_threads);

        std::set<std::size_t> pus;
        for (auto const& mask : masks)
        {
            HPX_TEST_EQ(hpx::threads::count(mask), std::size_t{1});
            pus.insert(hpx::threads::find_first(mask));
        }

        // every thread is bound to a PU of its own, none to the first core
        HPX_TEST_EQ(pus.size(), num_threads);
        HPX_TEST_EQ(topo.get_core_number(*pus.begin()), std::size_t{1});
    }
}

int main()
{
    auto const& topo = hpx::threads::create_topology();
    HPX_TEST_EQ(topo.get_number_of_cores(), std::size_t{4});
    HPX_TEST_EQ(topo.get_number_of_core_pus(0), std::size_t{1});
    HPX_TEST_EQ(topo.get_number_of_core_pus(1), std::size_t{2});

    test_distribution("scatter");
    test_distribution("balanced");

    return hpx::util::report_errors();
}
