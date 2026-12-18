//  Copyright (c) 2017-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Simple test verifying basic resource_partitioner functionality.

#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <cstddef>
#include <set>
#include <string>
#include <utility>
#include <vector>

// the number of processing units the main thread may run on
std::size_t main_thread_pus = 0;

int hpx_main()
{
    std::size_t num_threads = hpx::resource::get_num_threads("default");
    hpx::threads::thread_pool_base& tp =
        hpx::resource::get_thread_pool("default");

    auto used_pu_mask = tp.get_used_processing_units();
    HPX_TEST_EQ(hpx::threads::count(used_pu_mask), num_threads);

    for (std::size_t t = 0; t < num_threads; ++t)
    {
        auto thread_mask = hpx::resource::get_partitioner().get_pu_mask(t);
        HPX_TEST(hpx::threads::bit_or(used_pu_mask, thread_mask));
    }

    // the number of different cores the worker threads are bound to
    auto const& rp = hpx::resource::get_partitioner();
    auto const& topo = hpx::threads::get_topology();
    std::size_t const num_workers = hpx::get_os_thread_count();
    if (rp.get_affinity_data().affinities_disabled())
    {
        HPX_TEST_EQ(rp.get_num_worker_cores(),
            (std::min) (num_workers, topo.get_number_of_cores()));

        // the worker threads aren't bound: this one may run wherever the main
        // thread may
        if (main_thread_pus > 1)
        {
            HPX_TEST_EQ(
                hpx::threads::count(topo.get_cpubind_mask()), main_thread_pus);
        }
    }
    else
    {
        std::set<std::size_t> cores;
        for (std::size_t t = 0; t < num_workers; ++t)
        {
            auto const mask = rp.get_pu_mask(t);
            for (std::size_t pu = 0; pu != topo.get_number_of_pus(); ++pu)
            {
                if (hpx::threads::test(mask, pu))
                    cores.insert(topo.get_core_number(pu));
            }
        }
        HPX_TEST_EQ(rp.get_num_worker_cores(), cores.size());
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    main_thread_pus =
        hpx::threads::count(hpx::threads::create_topology().get_cpubind_mask());

    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=" +
        std::to_string(((std::min) (std::size_t(4),
            std::size_t(hpx::threads::hardware_concurrency()))))};

    // now run the test
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);

    // with more than one processing unit per core, compact puts several worker
    // threads on each core
    auto const cfg = init_args.cfg;
    for (char const* bind : {"compact", "scatter", "none"})
    {
        init_args.cfg = cfg;
        init_args.cfg.push_back(std::string("hpx.bind!=") + bind);
        HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    }
    return hpx::util::report_errors();
}
