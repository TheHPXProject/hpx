//  Copyright (c) 2026 Mohammad Izaan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

void test_select_numa_domain_worker()
{
    // 4 workers: workers {0, 2} on domain 0, workers {1, 3} on domain 1.
    hpx::threads::policies::detail::numa_domain_routing routing;
    routing.domain_workers = {{0, 2}, {1, 3}};
    routing.counters = std::make_unique<
        hpx::util::cache_aligned_data<std::atomic<std::size_t>>[]>(2);

    std::size_t const w0 =
        hpx::threads::policies::detail::select_numa_domain_worker(routing, 0);
    HPX_TEST_EQ(w0, std::size_t(0));

    std::size_t const w1 =
        hpx::threads::policies::detail::select_numa_domain_worker(routing, 0);
    HPX_TEST_EQ(w1, std::size_t(2));

    std::size_t const w2 =
        hpx::threads::policies::detail::select_numa_domain_worker(routing, 1);
    HPX_TEST_EQ(w2, std::size_t(1));

    // When the round-robin worker in the requested domain is inactive, select
    // the next active worker in that same domain.
    std::size_t const w3 =
        hpx::threads::policies::detail::select_numa_domain_worker(
            routing, 0, [](std::size_t worker) { return worker != 0; });
    HPX_TEST_EQ(w3, std::size_t(2));

    // When no worker in the requested domain is active, preserve the original
    // round-robin candidate in that domain.
    std::size_t const w4 =
        hpx::threads::policies::detail::select_numa_domain_worker(
            routing, 0, [](std::size_t) { return false; });
    HPX_TEST_EQ(w4, std::size_t(2));

    // Negative hint falls back to -1.
    HPX_TEST_EQ(
        hpx::threads::policies::detail::select_numa_domain_worker(routing, -1),
        static_cast<std::size_t>(-1));

    // Empty domain table falls back to -1.
    hpx::threads::policies::detail::numa_domain_routing empty_routing;
    HPX_TEST_EQ(hpx::threads::policies::detail::select_numa_domain_worker(
                    empty_routing, 0),
        static_cast<std::size_t>(-1));
}

int hpx_main()
{
    auto& rp = hpx::resource::get_partitioner();
    auto const& topo = hpx::threads::create_topology();
    std::size_t const num_workers = hpx::get_num_worker_threads();

    // A thread hint of -1 means no specific worker was requested and must retain
    // the scheduler's round-robin fallback.
    hpx::execution::parallel_executor fallback_exec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(
            hpx::threads::thread_schedule_hint_mode::thread, std::int16_t(-1)));
    HPX_TEST(hpx::async(fallback_exec, [] { return true; }).get());

    std::set<std::size_t> domains;
    for (std::size_t worker = 0; worker != num_workers; ++worker)
    {
        domains.insert(topo.get_numa_node_number(rp.get_pu_num(worker)));
    }

    for (std::size_t domain : domains)
    {
        hpx::execution::parallel_executor exec(
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                hpx::threads::thread_schedule_hint_mode::numa,
                static_cast<std::int16_t>(domain)));

        std::size_t const actual_domain = hpx::async(exec, [&rp, &topo] {
            hpx::this_thread::yield();
            std::size_t const worker = hpx::get_worker_thread_num();
            return topo.get_numa_node_number(rp.get_pu_num(worker));
        }).get();
        HPX_TEST_EQ_MSG(actual_domain, domain,
            hpx::resource::get_thread_pool(0)
                .get_scheduler()
                ->get_description());
    }

    return hpx::local::finalize();
}

void test_scheduler(
    int argc, char* argv[], char const* scheduler, bool strict_numa = false)
{
    std::string queuing = std::string("--hpx:queuing=") + scheduler;
    std::string strict = "--hpx:numa-sensitive=2";
    std::vector<char*> av;
    av.reserve(static_cast<std::size_t>(argc) + 2);
    av.push_back(argv[0]);

    for (int i = 1; i != argc; ++i)
    {
        std::string_view const arg(argv[i]);
        if (arg == "--hpx:queuing")
        {
            if (i + 1 != argc)
            {
                ++i;
            }
            continue;
        }
        if (arg.starts_with("--hpx:queuing="))
        {
            continue;
        }
        av.push_back(argv[i]);
    }

    av.push_back(queuing.data());
    if (strict_numa)
    {
        av.push_back(strict.data());
    }

    HPX_TEST_EQ(
        hpx::local::init(hpx_main, static_cast<int>(av.size()), av.data()), 0);
}

int main(int argc, char* argv[])
{
    test_select_numa_domain_worker();

    // local_queue_scheduler has no separate bound_queue_, so use strict NUMA
    // sensitivity to verify placement without cross-NUMA stealing.
    test_scheduler(argc, argv, "local", true);
    test_scheduler(argc, argv, "static");
    test_scheduler(argc, argv, "local-priority-fifo");
#if defined(HPX_HAVE_CXX11_STD_ATOMIC_128BIT)
    test_scheduler(argc, argv, "local-priority-lifo");
#endif
    test_scheduler(argc, argv, "static-priority");
    test_scheduler(argc, argv, "local-priority-tuned-fifo");

    return hpx::util::report_errors();
}
