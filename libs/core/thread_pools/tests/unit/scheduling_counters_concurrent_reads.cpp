//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The scheduling counters of a thread pool can be read from another thread
// while the workers write them (#8549). A thread outside the pool reads all of
// them in a loop while the workers run bursts of tasks in fast idle mode. Each
// worker's fast idle runs are read as one snapshot, so a run is never seen
// without its rounds and its time, and the counters of executed threads never
// go back. Run under ThreadSanitizer, the test also checks that none of these
// reads races with the workers' writes.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

namespace {

    constexpr std::size_t bursts = 200;
    constexpr std::size_t tasks_per_burst = 16;

    // bursts of short tasks separated by idle gaps long enough for the idle
    // workers to measure runs of fast idle rounds
    void run_bursts()
    {
        std::atomic<std::size_t> done{0};
        for (std::size_t b = 0; b != bursts; ++b)
        {
            std::vector<hpx::future<void>> burst;
            burst.reserve(tasks_per_burst);
            for (std::size_t t = 0; t != tasks_per_burst; ++t)
            {
                burst.push_back(hpx::async([&done] { ++done; }));
            }
            hpx::wait_all(burst);
            hpx::this_thread::sleep_for(std::chrono::microseconds(500));
        }
        HPX_TEST_EQ(done.load(), bursts * tasks_per_burst);
    }

    // A snapshot of one worker's runs: every run has at least one round and
    // takes at least a nanosecond (see fast_idle_rate::measure)
    void check_runs(hpx::threads::fast_idle_runs const& runs)
    {
        HPX_TEST_LTE(std::int64_t(0), runs.count);
        HPX_TEST_LTE(runs.count, runs.rounds);
        HPX_TEST_LTE(runs.count, runs.time_ns);
    }

    // read every counter of the pool until stop is set, return how often
    std::size_t read_counters(hpx::threads::thread_pool_base& pool,
        std::size_t const workers, std::atomic<bool> const& stop)
    {
        auto const all = static_cast<std::size_t>(-1);
#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
        std::vector<std::int64_t> executed(workers, 0);
#endif
        std::size_t reads = 0;
        while (!stop.load(std::memory_order_relaxed))
        {
            for (std::size_t w = 0; w != workers; ++w)
            {
                check_runs(pool.get_fast_idle_runs(w));

                HPX_TEST_LTE(
                    std::int64_t(0), pool.get_idle_loop_count(w, false));
                HPX_TEST_LTE(
                    std::int64_t(0), pool.get_busy_loop_count(w, false));

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
                std::int64_t const now = pool.get_executed_threads(w, false);
                HPX_TEST_LTE(executed[w], now);
                executed[w] = now;
#endif
            }

            check_runs(pool.get_fast_idle_runs(all));

            std::int64_t const utilization = pool.get_scheduler_utilization();
            HPX_TEST_LTE(std::int64_t(0), utilization);
            HPX_TEST_LTE(utilization, std::int64_t(100));

            std::int64_t const idle_cores = pool.get_idle_core_count();
            HPX_TEST_LTE(std::int64_t(0), idle_cores);
            HPX_TEST_LTE(idle_cores, static_cast<std::int64_t>(workers));

            ++reads;
        }
        return reads;
    }

    int hpx_main()
    {
        auto& pool = hpx::resource::get_thread_pool("default");
        std::size_t const workers = pool.get_os_thread_count();

        hpx::threads::add_scheduler_mode(
            hpx::threads::policies::scheduler_mode::fast_idle_mode);

        // the reader is an OS thread outside the pool, as a tool that samples
        // the counters while the application runs
        std::atomic<bool> stop{false};
        std::size_t reads = 0;
        std::thread reader([&] { reads = read_counters(pool, workers, stop); });

        run_bursts();

        stop.store(true, std::memory_order_relaxed);
        reader.join();

        hpx::threads::remove_scheduler_mode(
            hpx::threads::policies::scheduler_mode::fast_idle_mode);

        HPX_TEST_LT(std::size_t(0), reads);

        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    // up to 4 workers, fewer where the machine has fewer (more would
    // oversubscribe its cores, with the reader thread on top)
    unsigned int const workers =
        (std::min) (4u, hpx::threads::hardware_concurrency());
    init_args.cfg = {"hpx.os_threads=" + std::to_string(workers)};

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
