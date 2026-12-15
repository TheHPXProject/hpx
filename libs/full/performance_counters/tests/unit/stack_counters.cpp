//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// /threads/count/stack-allocations counts the thread objects with their own
// stack that a scheduler's queues create because none could be reused, and
// /threads/count/stack-cache-overflows the terminated ones they free because
// the cache for their stack size was full (hpx.thread_queue.
// cached_threads_count). Both are available for the locality, a pool and a
// worker thread, and support resetting. --scheduler picks one of the
// schedulers that count them.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

// set from --scheduler in main
hpx::resource::scheduling_policy scheduler =
    hpx::resource::scheduling_policy::local_priority_tuned_fifo;

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
// more threads than the cache can hold, see main for the configuration
constexpr std::int64_t num_tasks = 100;
constexpr std::int64_t init_threads = 10;
constexpr std::int64_t cached_threads = 4;

std::int64_t query(
    std::string const& instance, std::string const& name, bool reset = false)
{
    hpx::performance_counters::performance_counter counter(
        "/threads{locality#0/" + instance + "}/count/" + name);
    return counter.get_value<std::int64_t>(hpx::launch::sync, reset);
}

// The values of the workers, read first, then of the pool, then of the
// locality. Each queue belongs to exactly one worker and there is one pool,
// so a later read can only be larger.
void test_instances(std::string const& name)
{
    std::int64_t workers = 0;
    for (std::size_t i = 0; i != hpx::resource::get_num_threads("default"); ++i)
    {
        std::string const worker = "worker-thread#" + std::to_string(i);
        std::int64_t const value = query("pool#default/" + worker, name);
        HPX_TEST_LTE(value, query(worker, name));
        workers += value;
    }
    std::int64_t const pool = query("pool#default/total", name);
    HPX_TEST_LTE(workers, pool);
    HPX_TEST_LTE(pool, query("total", name));
}
#endif

int hpx_main()
{
    HPX_TEST_EQ(
        static_cast<int>(
            hpx::resource::get_partitioner().which_scheduler("default")),
        static_cast<int>(scheduler));

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
    std::int64_t const allocations = query("total", "stack-allocations");
    std::int64_t const overflows = query("total", "stack-cache-overflows");

    // The queues create their startup objects (init_threads_count) before
    // any thread runs.
    HPX_TEST_LT(std::int64_t(0), allocations);

    // All tasks are alive at the same time, so each needs its own object.
    // At most init_threads of them come from the cache.
    hpx::latch started(num_tasks + 1);
    hpx::latch release(1);
    hpx::latch finished(num_tasks + 1);
    for (std::int64_t i = 0; i != num_tasks; ++i)
    {
        hpx::post([&] {
            started.count_down(1);
            release.wait();
            finished.count_down(1);
        });
    }
    started.arrive_and_wait();
    HPX_TEST_LTE(num_tasks - init_threads,
        query("total", "stack-allocations") - allocations);

    // The tasks end together: their queue's cache takes cached_threads of
    // them and frees the others, less the few that other threads reuse in
    // between. Wait until they are cleaned up.
    release.count_down(1);
    finished.arrive_and_wait();

    std::int64_t const expected = num_tasks - cached_threads - init_threads;
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (query("total", "stack-cache-overflows") - overflows < expected &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST_LTE(expected, query("total", "stack-cache-overflows") - overflows);

    test_instances("stack-allocations");
    test_instances("stack-cache-overflows");

    // A reset starts the counts over, for all instances sharing the queues.
    HPX_TEST_LTE(num_tasks / 2, query("total", "stack-cache-overflows", true));
    HPX_TEST_LT(query("total", "stack-cache-overflows"), num_tasks / 2);
    HPX_TEST_LT(
        query("worker-thread#0", "stack-cache-overflows"), num_tasks / 2);
    HPX_TEST_LTE(num_tasks / 2, query("total", "stack-allocations", true));
    HPX_TEST_LT(query("total", "stack-allocations"), num_tasks / 2);
#endif

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("scheduler",
        hpx::program_options::value<std::string>()->default_value("tuned"),
        "tuned | local | workrequesting");

    // one worker, so that all tasks share a queue, and a small cache
    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = {"hpx.os_threads!=1",
        "hpx.thread_queue.init_threads_count!=10",
        "hpx.thread_queue.cached_threads_count!=4"};

    // pick the scheduler here rather than with --hpx:queuing, which may be
    // given on the command line as well (HPX_WITH_TESTS_COMMAND_LINE)
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const& vm) {
        std::string const name = vm["scheduler"].as<std::string>();
        if (name == "local")
        {
            scheduler = hpx::resource::scheduling_policy::local;
        }
#if defined(HPX_HAVE_WORK_REQUESTING_SCHEDULERS)
        else if (name == "workrequesting")
        {
            scheduler =
                hpx::resource::scheduling_policy::local_workrequesting_fifo;
        }
#endif
        else
        {
            HPX_TEST_EQ(name, std::string("tuned"));
        }
        rp.create_thread_pool("default", scheduler);
    };

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#endif
