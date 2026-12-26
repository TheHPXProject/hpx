//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The idle rate of a worker or a pool (/threads/idle-rate). A worker's times
// move when one of its thread phases ends and, while it is idle, after each
// step of its idle backoff (a sleep or a spin), so an idle worker is fully
// idle (10000). A worker in a thread phase that has not ended has no new data
// and keeps its last value (it returned 10000 before).

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

void spin(std::chrono::milliseconds d)
{
    auto const end = std::chrono::steady_clock::now() + d;
    while (std::chrono::steady_clock::now() < end)
    {
    }
}

// Waits until pred() is true, but not longer than the deadline, which is only
// there to end the test if pred() stays false.
template <typename Pred>
bool wait_for(Pred&& pred)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!pred())
    {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

int main()
{
#if defined(HPX_HAVE_THREAD_IDLE_RATES)
    using sched_type = hpx::threads::policies::local_priority_queue_scheduler<>;
    using hpx::threads::policies::scheduler_mode;

    // affinity_data::init accepts only as many workers as there are processing
    // units in the process mask
    auto const& topology = hpx::threads::create_topology();
#if defined(__APPLE__)
    std::size_t const available_pus = topology.get_number_of_pus();
#else
    std::size_t const available_pus =
        hpx::threads::count(topology.get_cpubind_mask());
#endif
    std::size_t const num_threads = (std::min) (std::size_t(2), available_pus);
    hpx::threads::policies::detail::affinity_data ad{};
    ad.init(num_threads, num_threads, 0, 1, 0, "core", "balanced", true);
    hpx::threads::policies::callback_notifier notifier{};
    hpx::threads::policies::thread_queue_init_parameters thread_queue_init{};
    sched_type::init_parameter_type scheduler_init(
        num_threads, ad, num_threads, thread_queue_init, "my_scheduler");
    hpx::threads::detail::network_background_callback_type network_callback{};

    // a backoff step after 1000 empty rounds (instead of the default 200000,
    // some milliseconds), so that idle workers take many steps in a test
    hpx::threads::thread_pool_init_parameters thread_pool_init("my_pool", 0,
        scheduler_mode::default_, num_threads, 0, notifier, ad,
        network_callback, 0, 1000, (std::numeric_limits<std::int64_t>::max)());

    auto scheduler = std::make_unique<sched_type>(scheduler_init);

    // The modes the thread manager sets (with the idle backoff), but without
    // stealing, so that the threads posted to worker 0 below run there.
    hpx::threads::mask_type workers;
    hpx::threads::resize(workers, num_threads);
    for (std::size_t i = 0; i != num_threads; ++i)
        hpx::threads::set(workers, i);
    scheduler->set_scheduler_mode(scheduler_mode::default_, workers);
    scheduler->remove_scheduler_mode(
        scheduler_mode::enable_stealing | scheduler_mode::enable_stealing_numa,
        workers);

    hpx::threads::detail::scheduled_thread_pool<sched_type> pool{
        std::move(scheduler), thread_pool_init};

    std::mutex m;
    std::unique_lock<std::mutex> l(m);
    pool.run(l, num_threads);

    auto const all = static_cast<std::size_t>(-1);
    hpx::execution::parallel_executor const on_worker_0(&pool,
        hpx::threads::thread_priority::default_,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(std::int16_t(0)));

    // nothing has run yet: fully idle
    HPX_TEST_EQ(pool.avg_idle_rate(all, false), std::int64_t(10000));

    // The tfunc time of an idle worker moves with its backoff steps, although
    // no thread returns.
    auto const wait_for_backoff_steps = [&] {
        std::vector<std::int64_t> before;
        for (std::size_t i = 0; i != num_threads; ++i)
            before.push_back(pool.get_cumulative_duration(i, false));
        for (std::size_t i = 0; i != num_threads; ++i)
        {
            HPX_TEST(wait_for([&] {
                return before[i] < pool.get_cumulative_duration(i, false);
            }));
        }
    };
    wait_for_backoff_steps();
    for (std::size_t i = 0; i != num_threads; ++i)
        HPX_TEST_EQ(pool.avg_idle_rate(i, false), std::int64_t(10000));

    // Worker 0 spins for 20 ms in one thread, which posts a second one that
    // runs until it is released. The second one is queued before the first
    // returns, so worker 0 takes no backoff step in between.
    std::atomic<bool> started(false);
    std::atomic<bool> release(false);
    std::atomic<bool> finished(false);
    pool.avg_idle_rate(all, true);
    hpx::post(on_worker_0, [&] {
        spin(std::chrono::milliseconds(20));
        hpx::post(on_worker_0, [&] {
            started = true;
            while (!release)
            {
            }
            finished = true;
        });
    });
    while (!started)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    // worker 0's rate of the interval with the first thread in it, then a
    // reset of worker 0 only, so that its next interval has no time in it
    std::int64_t const busy_rate = pool.avg_idle_rate(0, true);
    HPX_TEST_LT(busy_rate, std::int64_t(10000));
    std::int64_t const busy_tfunc = pool.get_cumulative_duration(0, false);

    // No time moves on worker 0 while its thread runs: it keeps its last
    // value. The other workers are idle and take backoff steps.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    HPX_TEST_EQ(pool.avg_idle_rate(0, false), busy_rate);
    for (std::size_t i = 1; i != num_threads; ++i)
        HPX_TEST_EQ(pool.avg_idle_rate(i, false), std::int64_t(10000));

    // The pool's rate is that of the summed times, and the thread that runs
    // is not in them before it returns: with an idle worker in the pool, the
    // interval has only idle time in it.
    if (num_threads > 1)
    {
        HPX_TEST_EQ(pool.avg_idle_rate(all, true), std::int64_t(10000));
    }

    // The thread returns; wait until worker 0 has added its time.
    release = true;
    HPX_TEST(wait_for([&] {
        return finished && pool.get_cumulative_duration(0, false) != busy_tfunc;
    }));
    HPX_TEST_LT(pool.avg_idle_rate(all, true), std::int64_t(10000));

    // No thread runs now: the workers back off, which moves their tfunc time
    // only, so the pool and all workers are fully idle. The workers share
    // their reset points with the pool, so they are read first, without a
    // reset.
    wait_for_backoff_steps();
    for (std::size_t i = 0; i != num_threads; ++i)
        HPX_TEST_EQ(pool.avg_idle_rate(i, false), std::int64_t(10000));
    HPX_TEST_EQ(pool.avg_idle_rate(all, true), std::int64_t(10000));

    pool.stop(l, true);
#endif

    return hpx::util::report_errors();
}
