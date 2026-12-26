//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx.fast_idle_cap_time: in fast idle mode, with the cap set, idle workers
// poll for a limited time before each backoff step. With a cap small enough
// to cut every run of rounds short, the workers still have to pick up every
// burst of tasks after an idle gap, in fast idle mode and in normal mode; the
// setting has to reach the configuration and the pool, and the workers have
// to count the runs of rounds they measured.

#include <hpx/execution.hpp>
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
#include <vector>

namespace {

    constexpr std::size_t bursts = 200;
    constexpr std::size_t tasks_per_burst = 16;

    // bursts of short tasks separated by idle gaps long enough for the idle
    // workers to run out of rounds and take backoff steps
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

    // Run a task on each worker, bound to it (its bound queue is never
    // stolen from), and wait for them all. A worker runs such a task in its
    // scheduling loop, after any measurement of a run of rounds it was in,
    // and it sees every change of the scheduler mode made before the task
    // was created; waiting for the task orders the worker's writes of its
    // counters before what the caller reads next.
    void synchronize_with_workers()
    {
        std::size_t const workers = hpx::get_num_worker_threads();
        std::vector<hpx::future<void>> tasks;
        tasks.reserve(workers);
        for (std::size_t w = 0; w != workers; ++w)
        {
            // launch::task: never run inline, as a child of this thread,
            // which would run it on this worker instead of w
            auto const bound_to_w =
                hpx::launch::task_policy(hpx::threads::thread_priority::bound,
                    hpx::threads::thread_stacksize::default_,
                    hpx::threads::thread_schedule_hint(
                        static_cast<std::int16_t>(w)));
            tasks.push_back(hpx::async(bound_to_w, [] {}));
        }
        hpx::wait_all(tasks);
    }

    // Stay idle until the workers have measured runs of rounds. A worker
    // measures a run only between two backoff steps of the same idle period,
    // and until it has measured its rate it runs fast_idle_round_cap rounds
    // (about 1000) before each step, so an idle period has to last more than
    // 2000 rounds for its first measurement. A round looks at the queues of
    // every other worker; in an unoptimized build it takes about half a
    // microsecond or more, so the gaps of 500 us between the bursts never get
    // that far. After its first measurement a worker caps the rounds before
    // each step at hpx.fast_idle_cap_time, and the gaps between the bursts
    // hold many steps. The idle periods start at a millisecond and double up
    // to 64 ms, for at most about 10 s, so that a fast build waits only as
    // long as it needs to.
    void wait_for_measured_runs(hpx::threads::thread_pool_base& pool)
    {
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(10);
        std::chrono::milliseconds idle(1);
        while (
            pool.get_fast_idle_runs(static_cast<std::size_t>(-1)).count == 0 &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::sleep_for(idle);
            idle = (std::min) (2 * idle, std::chrono::milliseconds(64));
        }
    }

    int hpx_main()
    {
        HPX_TEST_EQ(hpx::get_config_entry("hpx.fast_idle_cap_time", ""),
            std::string("2"));

        auto& pool = hpx::resource::get_thread_pool("default");

        hpx::threads::add_scheduler_mode(
            hpx::threads::policies::scheduler_mode::fast_idle_mode);
        wait_for_measured_runs(pool);
        run_bursts();

        hpx::threads::remove_scheduler_mode(
            hpx::threads::policies::scheduler_mode::fast_idle_mode);

        // and in normal mode, where the cap doesn't apply
        run_bursts();

        // the pool's cap, and the runs of rounds its workers measured: the
        // workers measure their runs in fast idle mode only, so the counters
        // are read after every worker has run a task in normal mode, when
        // all of the runs they measured are counted
        synchronize_with_workers();
        HPX_TEST_EQ(pool.get_fast_idle_cap_time(), 2.0);
        hpx::threads::fast_idle_runs const runs =
            pool.get_fast_idle_runs(static_cast<std::size_t>(-1));
        HPX_TEST_LT(std::int64_t(0), runs.count);
        HPX_TEST_LT(std::int64_t(0), runs.time_ns);
        // a cap of 2 us cuts every run to the rounds of about 2 us, at least
        // 1; the runs before a worker measured its rate have the old count
        // (fast_idle_round_cap), so most runs are far shorter than that
        std::int64_t const max_rounds =
            hpx::threads::policies::scheduler_base::fast_idle_round_cap(
                hpx::threads::get_self_id_data()
                    ->get_scheduler_base()
                    ->get_max_idle_loop_count());
        HPX_TEST_LTE(runs.count, runs.rounds);
        HPX_TEST_LT(runs.rounds, runs.count * (max_rounds / 4));

        return hpx::local::finalize();
    }

    int run_with_cap(char* argv0, std::string const& cap)
    {
        std::vector<char*> argv = {argv0, nullptr};
        hpx::local::init_params init_args;
        // up to 4 workers, fewer where the machine has fewer (more would
        // oversubscribe its cores)
        unsigned int const workers =
            (std::min) (4u, hpx::threads::hardware_concurrency());
        init_args.cfg = {"hpx.os_threads=" + std::to_string(workers),
            "hpx.fast_idle_cap_time=" + cap};
        return hpx::local::init(hpx_main, 1, argv.data(), init_args);
    }
}    // namespace

int main(int, char* argv[])
{
    // a cap of 2 us cuts every run of rounds to its minimum
    HPX_TEST_EQ(run_with_cap(argv[0], "2"), 0);
    return hpx::util::report_errors();
}
