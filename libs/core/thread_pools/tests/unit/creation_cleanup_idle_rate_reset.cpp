//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A reset of the creation and cleanup idle rates starts a new interval. While
// every worker runs a thread that has not returned no time moves, so a read
// right after a reset sees an empty interval and gets 10000 (no idle time).
// Reads with a reset while threads return must not give a negative rate.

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
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#if defined(HPX_HAVE_THREAD_IDLE_RATES) &&                                     \
    defined(HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES)
template <typename Pool>
hpx::execution::parallel_executor on_worker(Pool& pool, std::size_t i)
{
    return hpx::execution::parallel_executor(&pool,
        hpx::threads::thread_priority::default_,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(i)));
}

// runs empty threads on worker i, one after the other, until stop is set
template <typename Pool>
void run_chain(Pool& pool, std::size_t i, std::atomic<bool>& stop,
    std::atomic<std::size_t>& running)
{
    if (stop)
    {
        --running;
        return;
    }
    hpx::post(on_worker(pool, i),
        [&pool, i, &stop, &running] { run_chain(pool, i, stop, running); });
}
#endif

int main()
{
#if defined(HPX_HAVE_THREAD_IDLE_RATES) &&                                     \
    defined(HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES)
    using sched_type = hpx::threads::policies::local_priority_queue_scheduler<>;
    using hpx::threads::policies::scheduler_mode;

    // affinity_data::init accepts only as many workers as there are
    // processing units in the process mask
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

    hpx::threads::thread_pool_init_parameters thread_pool_init("my_pool", 0,
        scheduler_mode::default_, num_threads, 0, notifier, ad,
        network_callback);

    auto scheduler = std::make_unique<sched_type>(scheduler_init);

    // without stealing, so that each worker runs the thread posted to it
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

    // A worker's times move only when one of its threads returns, so run one
    // thread on each worker first. Without time to reset from, the reset
    // would copy only zeros and the test could not tell the fields apart.
    for (std::size_t i = 0; i != num_threads; ++i)
        hpx::post(on_worker(pool, i), [] {});
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (pool.get_cumulative_duration(i, false) == 0 &&
            std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        HPX_TEST_LT(std::int64_t(0), pool.get_cumulative_duration(i, false));
    }

    // one thread per worker that runs until it is released: no worker adds
    // time while it runs
    std::atomic<std::size_t> started(0);
    std::atomic<bool> release(false);
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        hpx::post(on_worker(pool, i), [&] {
            ++started;
            while (!release)
            {
            }
        });
    }
    while (started != num_threads)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    pool.avg_creation_idle_rate(all, true);
    HPX_TEST_EQ(pool.avg_creation_idle_rate(all, false), std::int64_t(10000));

    pool.avg_cleanup_idle_rate(all, true);
    HPX_TEST_EQ(pool.avg_cleanup_idle_rate(all, false), std::int64_t(10000));

    release = true;

    // A worker adds a thread's time to exec before it moves tfunc, and the
    // two are read separately, so a read can see more exec than tfunc time.
    // Read with a reset while the workers run short threads back to back.
    std::atomic<bool> stop(false);
    std::atomic<std::size_t> running(num_threads);
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        hpx::post(on_worker(pool, i),
            [&pool, i, &stop, &running] { run_chain(pool, i, stop, running); });
    }

    std::size_t negative = 0;
    auto const end = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (std::chrono::steady_clock::now() < end)
    {
        if (pool.avg_creation_idle_rate(all, true) < 0)
            ++negative;
        if (pool.avg_cleanup_idle_rate(all, true) < 0)
            ++negative;
    }
    HPX_TEST_EQ(negative, std::size_t(0));

    stop = true;
    while (running != 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));

    pool.stop(l, true);
#endif

    return hpx::util::report_errors();
}
