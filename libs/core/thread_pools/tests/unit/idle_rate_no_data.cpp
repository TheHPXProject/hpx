//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The idle rate of a worker or a pool (/threads/idle-rate) has no data for an
// interval in which no time moved, because a worker's times only move when a
// thread phase ends. While a thread runs it then keeps its last value (it
// returned 10000 before); with no thread running it is 10000 (fully idle).

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>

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

int main()
{
#if defined(HPX_HAVE_THREAD_IDLE_RATES)
    using sched_type = hpx::threads::policies::local_priority_queue_scheduler<>;

    std::size_t const num_threads = (std::min) (std::size_t(2),
        std::size_t(hpx::threads::hardware_concurrency()));
    hpx::threads::policies::detail::affinity_data ad{};
    ad.init(num_threads, num_threads, 0, 1, 0, "core", "balanced", true);
    hpx::threads::policies::callback_notifier notifier{};
    hpx::threads::policies::thread_queue_init_parameters thread_queue_init{};
    sched_type::init_parameter_type scheduler_init(
        num_threads, ad, num_threads, thread_queue_init, "my_scheduler");
    hpx::threads::detail::network_background_callback_type network_callback{};
    hpx::threads::thread_pool_init_parameters thread_pool_init("my_pool", 0,
        hpx::threads::policies::scheduler_mode::default_, num_threads, 0,
        notifier, ad, network_callback, 0,
        (std::numeric_limits<std::int64_t>::max)(),
        (std::numeric_limits<std::int64_t>::max)());

    std::unique_ptr<sched_type> scheduler{new sched_type(scheduler_init)};
    hpx::threads::detail::scheduled_thread_pool<sched_type> pool{
        std::move(scheduler), thread_pool_init};

    std::mutex m;
    std::unique_lock<std::mutex> l(m);
    pool.run(l, num_threads);

    auto const all = static_cast<std::size_t>(-1);

    // nothing has run yet: fully idle
    HPX_TEST_EQ(pool.avg_idle_rate(all, false), std::int64_t(10000));

    // One thread spins for 20 ms. A thread's time is added when it returns,
    // so wait until the pool's idle rate has data.
    std::atomic<bool> done(false);
    hpx::post(hpx::execution::parallel_executor{&pool}, [&done] {
        auto const end =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
        while (std::chrono::steady_clock::now() < end)
        {
        }
        done = true;
    });

    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while ((!done || pool.avg_idle_rate(all, false) == 10000) &&
        std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // The rates of the interval with the thread in it. The workers and the
    // pool share their reset points, so the workers are read first, without
    // a reset, and the pool's read resets them all.
    std::vector<std::int64_t> worker_rates;
    for (std::size_t i = 0; i != num_threads; ++i)
        worker_rates.push_back(pool.avg_idle_rate(i, false));
    HPX_TEST_LT(*std::min_element(worker_rates.begin(), worker_rates.end()),
        std::int64_t(10000));

    std::int64_t const pool_rate = pool.avg_idle_rate(all, true);
    HPX_TEST_LTE(std::int64_t(0), pool_rate);
    HPX_TEST_LT(pool_rate, std::int64_t(10000));

    // One thread runs and doesn't return, so no time moves after the reset.
    // Its worker and the pool keep their last values; an idle worker is
    // fully idle.
    std::atomic<bool> started(false);
    std::atomic<bool> release(false);
    std::atomic<bool> finished(false);
    hpx::post(hpx::execution::parallel_executor{&pool},
        [&started, &release, &finished] {
            started = true;
            while (!release)
            {
            }
            finished = true;
        });
    while (!started)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    std::size_t busy = num_threads;
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        if (pool.is_worker_active(i))
            busy = i;
    }
    HPX_TEST_NEQ(busy, num_threads);
    std::int64_t const busy_tfunc = pool.get_cumulative_duration(busy, false);

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        HPX_TEST_EQ(pool.avg_idle_rate(i, false),
            i == busy ? worker_rates[i] : std::int64_t(10000));
    }
    HPX_TEST_EQ(pool.avg_idle_rate(all, true), pool_rate);

    // The thread returns; wait until its worker has added the time and take
    // that interval out with a reset.
    release = true;
    auto const deadline2 =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while ((!finished || pool.is_worker_active(busy) ||
               pool.get_cumulative_duration(busy, false) == busy_tfunc) &&
        std::chrono::steady_clock::now() < deadline2)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST_LT(pool.avg_idle_rate(all, true), std::int64_t(10000));

    // No thread runs now and no time moves: fully idle.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    HPX_TEST_EQ(pool.avg_idle_rate(all, true), std::int64_t(10000));
    for (std::size_t i = 0; i != num_threads; ++i)
        HPX_TEST_EQ(pool.avg_idle_rate(i, true), std::int64_t(10000));

    pool.stop(l, true);
#endif

    return hpx::util::report_errors();
}
