//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Several threads outside the pool read and reset the same counter while the
// workers change it (#8549). Every executed thread has to be reported exactly
// once. Under ThreadSanitizer this also checks for data races.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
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
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

    constexpr std::size_t bursts = 500;
    constexpr std::size_t tasks_per_burst = 64;
    constexpr std::int64_t tasks = bursts * tasks_per_burst;
    constexpr auto all = static_cast<std::size_t>(-1);

    std::int64_t test_resets(bool const per_worker)
    {
        auto& pool = hpx::resource::get_thread_pool("default");
        std::size_t const workers = pool.get_os_thread_count();

        std::atomic<std::int64_t> reported{0};
        std::atomic<bool> stop{false};
        std::atomic<int> readers{0};
        auto const read = [&] {
            for (bool first = true; !stop.load(std::memory_order_relaxed);
                first = false)
            {
                for (std::size_t w = 0; w != (per_worker ? workers : 1); ++w)
                {
                    std::int64_t const n =
                        pool.get_executed_threads(per_worker ? w : all, true);
                    HPX_TEST_LTE(std::int64_t(0), n);
                    reported += n;
                }
                if (first)
                    ++readers;
            }
        };

        pool.get_executed_threads(all, true);
        std::thread reader1(read);
        std::thread reader2(read);
        while (readers != 2)
            std::this_thread::yield();

        for (std::size_t b = 0; b != bursts; ++b)
        {
            std::vector<hpx::future<void>> burst;
            burst.reserve(tasks_per_burst);
            for (std::size_t t = 0; t != tasks_per_burst; ++t)
                burst.push_back(hpx::async([] {}));
            hpx::wait_all(burst);
        }

        stop.store(true, std::memory_order_relaxed);
        reader1.join();
        reader2.join();

        // a worker counts a thread only after its future became ready
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do
        {
            reported += pool.get_executed_threads(all, true);
        } while (
            reported < tasks && std::chrono::steady_clock::now() < deadline);
        return reported;
    }

#if defined(HPX_HAVE_THREAD_IDLE_RATES)
    // Averages and rates must not be negative after a reset, also if no thread
    // ended since then or a phase ends while the counters are read.
    void test_averages()
    {
        using pool_type = hpx::threads::thread_pool_base;
        using getter_type = std::int64_t (pool_type::*)(std::size_t, bool);
        getter_type const getters[] = {
            &pool_type::avg_idle_rate,
            &pool_type::get_thread_duration,
            &pool_type::get_thread_phase_duration,
            &pool_type::get_thread_overhead,
            &pool_type::get_thread_phase_overhead,
            &pool_type::get_cumulative_thread_overhead,
#if defined(HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES)
            &pool_type::avg_creation_idle_rate,
            &pool_type::avg_cleanup_idle_rate,
#endif
#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS)
            &pool_type::get_background_overhead,
            &pool_type::get_background_send_overhead,
            &pool_type::get_background_receive_overhead,
#endif
        };

        auto& pool = hpx::resource::get_thread_pool("default");
        auto const run_burst = [](int const yields) {
            std::vector<hpx::future<void>> burst;
            burst.reserve(tasks_per_burst);
            for (std::size_t t = 0; t != tasks_per_burst; ++t)
            {
                burst.push_back(hpx::async([yields] {
                    for (int y = 0; y != yields; ++y)
                        hpx::this_thread::yield();
                }));
            }
            hpx::wait_all(burst);
        };

        // threads that yield have more phases than there are threads
        run_burst(10);
        pool.get_thread_overhead(all, true);
        run_burst(0);
        HPX_TEST_LTE(std::int64_t(0), pool.get_thread_overhead(all, false));

        std::atomic<bool> stop{false};
        std::atomic<int> readers{0};
        auto const read = [&] {
            for (bool first = true; !stop.load(std::memory_order_relaxed);
                first = false)
            {
                for (getter_type const getter : getters)
                    HPX_TEST_LTE(std::int64_t(0), (pool.*getter)(all, true));
                if (first)
                    ++readers;
            }
        };
        std::thread reader1(read);
        std::thread reader2(read);
        while (readers != 2)
            std::this_thread::yield();

        for (std::size_t b = 0; b != bursts; ++b)
            run_burst(1);
        stop.store(true, std::memory_order_relaxed);
        reader1.join();
        reader2.join();
    }
#endif

    int hpx_main()
    {
        for (int i = 0; i != 3; ++i)
            for (bool per_worker : {true, false})
            {
                std::int64_t const n = test_resets(per_worker);
                std::cout << (per_worker ? "per worker " : "all        ") << n
                          << std::endl;
                HPX_TEST_LTE(tasks, n);
                // the runtime may run a few threads of its own
                HPX_TEST_LTE(n, tasks + 16);
            }
#if defined(HPX_HAVE_THREAD_IDLE_RATES)
        test_averages();
#endif
        return hpx::local::finalize();
    }
}    // namespace

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=" +
        std::to_string((std::min) (4u, hpx::threads::hardware_concurrency()))};
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
