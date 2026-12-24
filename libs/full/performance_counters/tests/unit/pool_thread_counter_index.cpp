//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The counters created by locality_pool_thread_counter_creator (here
// /threads/count/instantaneous/pending) and by
// locality_pool_thread_no_total_counter_creator (here
// /threads/idle-loop-count/instantaneous) accept a worker thread of a pool
// (pool#<name>/worker-thread#N) only if that pool has the worker, as they do
// for a worker of the default pool (worker-thread#N). Each of the two pools
// here has one worker, so worker-thread#1 is a worker of the locality but of
// neither pool.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/performance_counters.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <string>

std::string counter_name(std::string const& instance, std::string const& name)
{
    return "/threads{locality#0/" + instance + "}/" + name;
}

// whether creating the counter fails; if it doesn't, its value is read
bool query_throws(std::string const& instance, std::string const& name)
{
    try
    {
        hpx::performance_counters::performance_counter const counter(
            counter_name(instance, name));
        HPX_TEST_LTE(std::int64_t(0),
            counter.get_value<std::int64_t>(hpx::launch::sync));
    }
    catch (hpx::exception const&)
    {
        return true;
    }
    return false;
}

void test_counter(std::string const& name)
{
    // the pools, their workers and the default pool's worker
    for (std::string const instance : {"pool#default/total", "pool#extra/total",
             "pool#default/worker-thread#0", "pool#extra/worker-thread#0",
             "worker-thread#0"})
    {
        HPX_TEST_MSG(!query_throws(instance, name), name + " " + instance);
    }

    // workers the pool doesn't have
    for (std::string const instance : {"pool#default/worker-thread#1",
             "pool#extra/worker-thread#1", "pool#extra/worker-thread#1000",
             "worker-thread#1", "worker-thread#1000"})
    {
        HPX_TEST_MSG(query_throws(instance, name), name + " " + instance);
    }
}

int hpx_main()
{
    HPX_TEST_EQ(hpx::resource::get_num_threads("default"), std::size_t(1));
    HPX_TEST_EQ(hpx::resource::get_num_threads("extra"), std::size_t(1));

    // this one has no total for the locality
    std::string const idle_loops = "idle-loop-count/instantaneous";
    HPX_TEST(query_throws("total", idle_loops));
    test_counter(idle_loops);

    std::string const pending = "count/instantaneous/pending";
    HPX_TEST(!query_throws("total", pending));
    test_counter(pending);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.cfg = {"hpx.force_min_os_threads!=2"};
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool(
            "default", hpx::resource::scheduling_policy::local_priority_fifo);

        // a second pool, on the first processing unit
        rp.create_thread_pool(
            "extra", hpx::resource::scheduling_policy::local_priority_fifo);
        rp.add_resource(rp.numa_domains()[0].cores()[0].pus()[0], "extra");
    };

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#endif
