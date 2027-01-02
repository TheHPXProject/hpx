//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// numa-balanced has to bind every thread, also if the threads can't be divided
// evenly among more than two NUMA domains. This runs on four domains with four
// PUs each, and on four domains of one core each with 1, 2, 2, and 2 PUs.

#include <hpx/modules/affinity.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#include <set>
#include <vector>

int main()
{
    auto const& topo = hpx::threads::create_topology();
    HPX_TEST_EQ(topo.get_number_of_numa_nodes(), std::size_t{4});

    std::size_t const num_pus = topo.get_number_of_pus();
    HPX_TEST(num_pus == 16 || num_pus == 7);

    for (std::size_t num_threads = 1; num_threads <= num_pus; ++num_threads)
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
        std::vector<std::size_t> threads_numa(topo.get_number_of_numa_nodes());
        for (std::size_t i = 0; i != num_threads; ++i)
        {
            HPX_TEST_EQ(hpx::threads::count(masks[i]), std::size_t{1});
            if (hpx::threads::any(masks[i]))
            {
                auto const mask_pu = hpx::threads::find_first(masks[i]);
                HPX_TEST_EQ(pu_nums[i], mask_pu);
                pus.insert(mask_pu);
                ++threads_numa[topo.get_numa_node_number(mask_pu)];
            }
        }

        // every thread is bound to a PU of its own
        HPX_TEST_EQ(pus.size(), num_threads);

        // the last one of equal domains must not be left without threads
        if (num_pus == 16 && num_threads == 6)
        {
            HPX_TEST(threads_numa == std::vector<std::size_t>({2, 1, 2, 1}));
        }
    }

    // more threads than PUs have to be reported if ec doesn't throw as well
    hpx::error_code ec(hpx::throwmode::lightweight);
    std::vector<hpx::threads::mask_type> masks;
    std::vector<std::size_t> pu_nums;

    hpx::threads::parse_affinity_options("numa-balanced", masks, 0,
        topo.get_number_of_cores(), num_pus + 1, pu_nums, false, ec);
    HPX_TEST_EQ(ec.value(), static_cast<int>(hpx::error::bad_parameter));

    return hpx::util::report_errors();
}
