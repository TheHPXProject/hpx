//  Copyright (c) 2027 Sachin Durairaj
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Every PU that has a thread bound to it has to be used, also if the cores of
// the NUMA domains have different numbers of PUs. This runs on four domains of
// one core each with 1, 2, 2, and 2 PUs.

#include <hpx/modules/affinity.hpp>
#include <hpx/modules/ini.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#include <set>

int main()
{
    auto const& topo = hpx::threads::create_topology();
    HPX_TEST_EQ(topo.get_number_of_numa_nodes(), std::size_t{4});
    HPX_TEST_EQ(topo.get_number_of_pus(), std::size_t{7});

    hpx::util::section config;
    config.add_entry("hpx.os_threads", "7");
    config.add_entry("hpx.scheduler", "local-priority-fifo");

    hpx::threads::policies::detail::affinity_data affinity_data;
    affinity_data.init(7, 4, 0, 1, 0, "pu", "balanced", false);

    auto const rp = hpx::resource::detail::make_partitioner(
        hpx::resource::partitioner_mode::default_, config, affinity_data);

    std::set<std::size_t> pus;
    for (auto const& domain : rp.numa_domains())
    {
        for (auto const& core : domain.cores())
        {
            for (auto const& pu : core.pus())
            {
                pus.insert(pu.id());
            }
        }
    }
    HPX_TEST_EQ(pus.size(), std::size_t{7});

    hpx::resource::detail::delete_partitioner();

    return hpx::util::report_errors();
}
