//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx.max_busy_poll_time: a worker that only runs threads, without becoming
// idle, also does background work once the given time passed since it last
// did. With a busy loop count that never runs out, a busy worker of a
// standalone pool does no background work while the setting is 0, and does
// background work while it is set. The setting also has to reach the
// configuration and the pools of the runtime.

#include <hpx/execution.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

    constexpr std::size_t tasks = 4;
    constexpr auto busy_time = std::chrono::milliseconds(50);

    // true while all tasks run, which keeps the worker busy
    std::atomic<bool> busy(false);
    std::atomic<std::size_t> busy_background_calls(0);
    std::atomic<std::size_t> tasks_running(0);
    std::atomic<std::size_t> tasks_done(0);
    // end of the busy time in steady clock nanoseconds, 0 until all tasks run
    std::atomic<std::int64_t> busy_deadline_ns(0);

    std::int64_t now_ns()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }

    bool count_background_work()
    {
        if (busy.load())
            ++busy_background_calls;
        return false;
    }

    // runs work items of about 1 us and yields after each one until the busy
    // time is over: a yielded thread goes back to the worker's queue right
    // away, so the worker always has a thread to run next and never takes the
    // branch for an empty queue (which does background work as well); the
    // busy time starts when the last task starts, so all of it is counted
    void busy_task()
    {
        if (++tasks_running == tasks)
        {
            busy_deadline_ns =
                now_ns() + std::chrono::nanoseconds(busy_time).count();
            busy = true;
        }
        while (true)
        {
            std::int64_t const deadline = busy_deadline_ns.load();
            if (deadline != 0 && now_ns() >= deadline)
                break;
            auto const start = std::chrono::steady_clock::now();
            while (std::chrono::steady_clock::now() - start <
                std::chrono::microseconds(1))
            {
            }
            hpx::this_thread::yield();
        }
        busy = false;
        ++tasks_done;
    }

    // the background work calls made while one worker of a standalone pool
    // was busy, with the given hpx.max_busy_poll_time
    std::size_t busy_background_work(double max_busy_poll_time)
    {
        using sched_type =
            hpx::threads::policies::local_priority_queue_scheduler<>;

        busy = false;
        busy_background_calls = 0;
        tasks_running = 0;
        tasks_done = 0;
        busy_deadline_ns = 0;

        std::size_t const num_threads = 1;
        hpx::threads::policies::detail::affinity_data ad{};
        ad.init(num_threads, num_threads, 0, 1, 0, "core", "balanced", true);
        hpx::threads::policies::callback_notifier notifier{};
        hpx::threads::policies::thread_queue_init_parameters
            thread_queue_init{};
        sched_type::init_parameter_type scheduler_init(num_threads, ad,
            num_threads, thread_queue_init, "busy_poll_scheduler");

#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
        hpx::threads::detail::network_background_callback_type
            network_callback = [](std::size_t, std::int64_t&, std::int64_t&) {
                return count_background_work();
            };
#else
        hpx::threads::detail::network_background_callback_type
            network_callback =
                [](std::size_t) { return count_background_work(); };
#endif

        // neither the busy nor the idle loop count ever runs out
        hpx::threads::thread_pool_init_parameters thread_pool_init(
            "busy_poll_pool", 0,
            hpx::threads::policies::scheduler_mode::default_, num_threads, 0,
            notifier, ad, network_callback, num_threads,
            (std::numeric_limits<std::int64_t>::max)(),
            (std::numeric_limits<std::int64_t>::max)());
        thread_pool_init.max_busy_poll_time_ = max_busy_poll_time;

        // the thread manager sets the scheduler mode of the pools it creates
        auto scheduler = std::make_unique<sched_type>(scheduler_init);
        hpx::threads::mask_type mask = hpx::threads::mask_type();
        hpx::threads::resize(mask, num_threads);
        hpx::threads::set(mask, 0);
        scheduler->set_scheduler_mode(
            hpx::threads::policies::scheduler_mode::default_, mask);
        hpx::threads::detail::scheduled_thread_pool<sched_type> pool{
            std::move(scheduler), thread_pool_init};
        HPX_TEST_EQ(pool.get_max_busy_poll_time(), max_busy_poll_time);
        hpx::execution::parallel_executor exec{&pool};

        std::mutex m;
        std::unique_lock<std::mutex> l(m);
        pool.run(l, num_threads);

        for (std::size_t t = 0; t != tasks; ++t)
        {
            hpx::post(exec, &busy_task);
        }
        while (tasks_done.load() != tasks)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        pool.stop(l, true);
        return busy_background_calls.load();
    }

    int hpx_main()
    {
        HPX_TEST_EQ(hpx::get_config_entry("hpx.max_busy_poll_time", ""),
            std::string("50"));
        HPX_TEST_EQ(
            hpx::resource::get_thread_pool("default").get_max_busy_poll_time(),
            50.0);
        return hpx::local::finalize();
    }
}    // namespace

int main(int, char* argv[])
{
    // off: a busy worker does background work every
    // hpx.max_busy_loop_count threads only, here never
    HPX_TEST_EQ(busy_background_work(0.0), std::size_t(0));

    // after 100 us: at most once per 100 us of the 50 ms of busy time, plus
    // the first check; the lower bound leaves room for a loaded machine
    std::size_t const calls = busy_background_work(100.0);
    HPX_TEST_LTE(std::size_t(5), calls);
    HPX_TEST_LTE(calls, std::size_t(501));

    std::vector<char*> args = {argv[0], nullptr};
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=1", "hpx.max_busy_poll_time=50"};
    HPX_TEST_EQ(hpx::local::init(hpx_main, 1, args.data(), init_args), 0);

    return hpx::util::report_errors();
}
