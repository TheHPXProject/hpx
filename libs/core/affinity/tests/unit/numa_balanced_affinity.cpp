//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/affinity.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#include <set>
#include <vector>

namespace {
    void test_distribution(
        hpx::threads::topology const& topo, char const* distribution)
    {
        constexpr std::size_t num_threads = 4;
        std::vector<hpx::threads::mask_type> masks;
        std::vector<std::size_t> pu_nums;

        hpx::threads::parse_affinity_options(distribution, masks, 0,
            topo.get_number_of_cores(), num_threads, pu_nums, false);

        HPX_TEST_EQ(masks.size(), num_threads);
        HPX_TEST_EQ(pu_nums.size(), num_threads);
        if (masks.size() != num_threads || pu_nums.size() != num_threads)
            return;

        std::set<std::size_t> numa_nodes;
        for (std::size_t i = 0; i != num_threads; ++i)
        {
            HPX_TEST_EQ(hpx::threads::count(masks[i]), std::size_t{1});
            if (hpx::threads::any(masks[i]))
            {
                auto const mask_pu = hpx::threads::find_first(masks[i]);
                HPX_TEST_EQ(pu_nums[i], mask_pu);
                numa_nodes.insert(topo.get_numa_node_number(mask_pu));
            }
        }
        HPX_TEST_EQ(numa_nodes.size(), std::size_t{2});
    }
}    // namespace

int main()
{
    auto const& topo = hpx::threads::create_topology();
    HPX_TEST_EQ(topo.get_number_of_numa_nodes(), std::size_t{2});
    HPX_TEST_EQ(topo.get_number_of_cores(), std::size_t{6});
    test_distribution(topo, "balanced");
    test_distribution(topo, "numa-balanced");
    return hpx::util::report_errors();
}
