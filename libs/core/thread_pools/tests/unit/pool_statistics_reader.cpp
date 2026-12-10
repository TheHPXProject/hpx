//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// threads::thread_pool_statistics reads the workers of a pool and gives the
// changes since its previous read: the sums over the workers, the idle rate
// as the ratio of the summed times, the idle rate when no time moved (the
// last value while a thread runs, fully idle otherwise), and an estimate when
// another reader reset a total in between.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/threading_base.hpp>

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

using sched_type = hpx::threads::policies::local_priority_queue_scheduler<>;
using pool_type = hpx::threads::detail::scheduled_thread_pool<sched_type>;

void spin(std::chrono::milliseconds d)
{
    auto const end = std::chrono::steady_clock::now() + d;
    while (std::chrono::steady_clock::now() < end)
    {
    }
}

// posts n tasks to the pool and waits until all of them have finished
void run_tasks(pool_type& pool, std::atomic<int>& done, int n)
{
    int const target = done.load() + n;
    for (int i = 0; i != n; ++i)
    {
        hpx::post(hpx::execution::parallel_executor{&pool}, [&done] {
            spin(std::chrono::milliseconds(2));
            ++done;
        });
    }
    while (done.load() != target)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
// a thread is counted as executed after its function has returned
void wait_for_executed(pool_type& pool, std::int64_t n)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (pool.get_executed_threads(static_cast<std::size_t>(-1), false) < n &&
        std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
#endif

int main()
{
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
    pool_type pool{std::move(scheduler), thread_pool_init};

    std::mutex m;
    std::unique_lock<std::mutex> l(m);
    pool.run(l, num_threads);

    std::atomic<int> done(0);
    hpx::threads::thread_pool_statistics stats(pool, num_threads);

    // nothing has run yet
    stats.update();
    HPX_TEST_EQ(stats.total().executed_threads, std::int64_t(0));
    HPX_TEST_EQ(stats.total().idle_rate,
        hpx::threads::idle_rate_tracker::initial_value);

    int const n = 20;
    run_tasks(pool, done, n);
#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
    wait_for_executed(pool, n);
#endif
    stats.update();

    // the pool's values are the sums over its workers
    std::int64_t executed = 0;
    std::int64_t exec = 0;
    std::int64_t tfunc = 0;
    std::int64_t queue_length = 0;
    for (auto const& w : stats.workers())
    {
        executed += w.executed_threads;
        exec += w.exec_time;
        tfunc += w.tfunc_time;
        queue_length += w.queue_length;
        HPX_TEST_LTE(std::int64_t(0), w.idle_rate);
        HPX_TEST_LTE(w.idle_rate, std::int64_t(10000));
    }
    HPX_TEST_EQ(stats.total().executed_threads, executed);
    HPX_TEST_EQ(stats.total().exec_time, exec);
    HPX_TEST_EQ(stats.total().tfunc_time, tfunc);
    HPX_TEST_EQ(stats.total().queue_length, queue_length);
    HPX_TEST_LTE(stats.max_queue_length(), queue_length);

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
    HPX_TEST_EQ(stats.total().executed_threads, std::int64_t(n));
#endif

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS) &&                              \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
    // the tasks spun for 40 ms in total
    HPX_TEST_LT(std::int64_t(0), exec);

    // the pool's idle rate is the ratio of the summed times
    std::int64_t const pool_rate = stats.total().idle_rate;
    HPX_TEST_EQ(pool_rate,
        hpx::threads::idle_rate_tracker().update(exec, tfunc, false));
    HPX_TEST_LT(pool_rate, std::int64_t(10000));

    std::vector<std::int64_t> worker_rates;
    for (auto const& w : stats.workers())
        worker_rates.push_back(w.idle_rate);

    // One thread runs and doesn't return, so no time moves. Its worker and
    // the pool keep their last idle rates, an idle worker is fully idle.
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
    stats.update();

    HPX_TEST_EQ(stats.total().exec_time, std::int64_t(0));
    HPX_TEST_EQ(stats.total().tfunc_time, std::int64_t(0));
    HPX_TEST_EQ(stats.total().idle_rate, pool_rate);
    for (std::size_t i = 0; i != stats.workers().size(); ++i)
    {
        HPX_TEST_EQ(stats.workers()[i].idle_rate,
            i == busy ? worker_rates[i] : std::int64_t(10000));
    }

    // The thread returns; wait until its worker has added the time.
    release = true;
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while ((!finished || pool.is_worker_active(busy) ||
               pool.get_cumulative_duration(busy, false) == busy_tfunc) &&
        std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    stats.update();
    HPX_TEST_LT(stats.total().idle_rate, std::int64_t(10000));

    // No thread runs on the pool now, so no time moves: the deltas are 0 and
    // the pool and all workers are fully idle.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    stats.update();

    HPX_TEST_EQ(stats.total().exec_time, std::int64_t(0));
    HPX_TEST_EQ(stats.total().tfunc_time, std::int64_t(0));
    HPX_TEST_EQ(stats.total().idle_rate, std::int64_t(10000));
    for (auto const& w : stats.workers())
        HPX_TEST_EQ(w.idle_rate, std::int64_t(10000));
#endif

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
    // Another reader resets the executed-threads counter, so a worker's total
    // can drop below the one read before. What was read after the reset is
    // then taken as new, instead of a negative change.
    stats.update();
    std::vector<std::int64_t> before;
    for (std::size_t i = 0; i != num_threads; ++i)
        before.push_back(pool.get_executed_threads(i, false));
    pool.get_executed_threads(static_cast<std::size_t>(-1), true);

    int const m_tasks = 3;
    run_tasks(pool, done, m_tasks);
    wait_for_executed(pool, m_tasks);
    stats.update();

    // one worker ran at least half of the first 20 tasks, more than the 3
    // run now, so its total went down
    bool went_down = false;
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        std::int64_t const after = pool.get_executed_threads(i, false);
        std::int64_t const delta = stats.workers()[i].executed_threads;
        HPX_TEST_LTE(std::int64_t(0), delta);
        if (after < before[i])
        {
            went_down = true;
            HPX_TEST_EQ(delta, after);
        }
        else
        {
            HPX_TEST_EQ(delta, after - before[i]);
        }
    }
    HPX_TEST(went_down);
#endif

    pool.stop(l, true);

    return hpx::util::report_errors();
}
