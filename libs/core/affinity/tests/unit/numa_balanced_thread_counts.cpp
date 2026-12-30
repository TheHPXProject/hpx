//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// numa-balanced has to bind every thread, also if the threads can't be divided
// evenly among more than two NUMA domains.

#include <hpx/modules/affinity.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#include <set>
#include <vector>

int main()
{
    auto const& topo = hpx::threads::create_topology();
    HPX_TEST_EQ(topo.get_number_of_numa_nodes(), std::size_t{4});
    HPX_TEST_EQ(topo.get_number_of_pus(), std::size_t{16});

    for (std::size_t num_threads = 1; num_threads <= topo.get_number_of_pus();
        ++num_threads)
    {
        std::vector<hpx::threads::mask_type> masks;
        std::vector<std::size_t> pu_nums;

        hpx::threads::parse_affinity_options("numa-balanced", masks, 0,
            topo.get_number_of_cores(), num_threads, pu_nums, false);

        HPX_TEST_EQ(masks.size(), num_threads);
        HPX_TEST_EQ(pu_nums.size(), num_threads);
        if (masks.size() != num_threads || pu_nums.size() != num_threads)
            continue;

        std::set<std::size_t> pus;
        for (std::size_t i = 0; i != num_threads; ++i)
        {
            HPX_TEST_EQ(hpx::threads::count(masks[i]), std::size_t{1});
            if (hpx::threads::any(masks[i]))
            {
                auto const mask_pu = hpx::threads::find_first(masks[i]);
                HPX_TEST_EQ(pu_nums[i], mask_pu);
                pus.insert(mask_pu);
            }
        }

        // every thread is bound to a PU of its own
        HPX_TEST_EQ(pus.size(), num_threads);
    }
    return hpx::util::report_errors();
}
