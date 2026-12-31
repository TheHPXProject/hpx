//  Copyright (c) 2026 Pray Dharmesh Karia
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/topology.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

namespace {
    std::size_t constexpr workers = 4;

    struct startup_test_scheduler
      : hpx::threads::policies::local_priority_queue_scheduler<>
    {
        using base_type =
            hpx::threads::policies::local_priority_queue_scheduler<>;
        using base_type::base_type;

        auto& get_pu_mutex(std::size_t worker)
        {
            // Fail only in the launch path, before that worker can start.
            if (worker == fail_at)
            {
                fail_at = (std::numeric_limits<std::size_t>::max)();
                throw std::system_error(std::make_error_code(
                    std::errc::resource_unavailable_try_again));
            }
            return base_type::get_pu_mutex(worker);
        }

        std::size_t fail_at = (std::numeric_limits<std::size_t>::max)();
    };

    void test_startup(std::size_t fail_at)
    {
        using namespace hpx::threads;
        policies::detail::affinity_data affinity;
        affinity.init(workers, workers, 0, 1, 0, "core", "balanced", true);

        std::atomic<std::size_t> started{0};
        std::atomic<std::size_t> stopped{0};
        policies::callback_notifier notifier;
        notifier.add_on_start_thread_callback(
            [&started](auto...) { ++started; });
        notifier.add_on_stop_thread_callback(
            [&stopped](auto...) { ++stopped; });

        policies::thread_queue_init_parameters queue_init{};
        startup_test_scheduler::init_parameter_type scheduler_init(
            workers, affinity, workers, queue_init, "startup_test_scheduler");
        auto scheduler =
            std::make_unique<startup_test_scheduler>(scheduler_init);
        if (fail_at != workers)
            scheduler->fail_at = fail_at;

        auto const max_count = (std::numeric_limits<std::int64_t>::max)();
        std::string const pool_name("startup_test_pool");
        detail::network_background_callback_type const network_callback{};
        thread_pool_init_parameters const pool_init(pool_name, 0,
            policies::scheduler_mode::default_, workers, 0, notifier, affinity,
            network_callback, 0, max_count, max_count);
        detail::scheduled_thread_pool<startup_test_scheduler> pool(
            std::move(scheduler), pool_init);

        std::mutex mutex;
        std::unique_lock<std::mutex> lock(mutex);
        bool const success = pool.run(lock, workers);
        HPX_TEST_EQ(success, fail_at == workers);
        if (success)
        {
            HPX_TEST_EQ(pool.get_os_thread_count(), workers);
            pool.stop(lock);
        }
        else
        {
            for (std::size_t worker = 0; worker != fail_at; ++worker)
            {
                HPX_TEST(pool.get_state(worker) == hpx::state::stopped);
            }
        }

        HPX_TEST_EQ(started.load(), fail_at);
        HPX_TEST_EQ(stopped.load(), fail_at);
        HPX_TEST_EQ(pool.get_os_thread_count(), std::size_t{0});
    }

    // A pool must not count as running before each of its workers has created
    // its queues, nor accept HPX threads. The parcelports create some as soon
    // as the pool is running.
    void test_running_only_with_all_workers()
    {
        using namespace hpx::threads;
        policies::detail::affinity_data affinity;
        affinity.init(workers, workers, 0, 1, 0, "core", "balanced", true);

        using pool_type = detail::scheduled_thread_pool<startup_test_scheduler>;
        std::atomic<pool_type*> pool_ptr{nullptr};
        std::atomic<bool> others_ready{false};
        std::atomic<bool> pool_running{false};
        std::atomic<std::size_t> refused{0};

        // Called before the worker creates its queues. The last one waits
        // until all others are ready, and then looks at the pool.
        policies::callback_notifier notifier;
        notifier.add_on_start_thread_callback(
            [&](std::size_t const worker, auto...) {
                if (worker != workers - 1)
                    return;

                pool_type& pool = *pool_ptr.load(std::memory_order_acquire);
                auto const ready = [&pool] {
                    for (std::size_t i = 0; i != workers - 1; ++i)
                    {
                        if (pool.get_state(i) < hpx::state::starting)
                            return false;
                    }
                    return true;
                };

                auto const start = std::chrono::steady_clock::now();
                while (!ready() &&
                    std::chrono::steady_clock::now() - start <
                        std::chrono::seconds(10))
                {
                    std::this_thread::yield();
                }
                others_ready.store(ready(), std::memory_order_relaxed);

                // New HPX threads are refused. More than one, as each goes to
                // the queue of another worker.
                for (std::size_t i = 0; i != workers; ++i)
                {
                    thread_init_data data(
                        make_thread_function_nullary([] {}), "refused");
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    pool.create_work(data, ec);
                    if (ec)
                        refused.fetch_add(1, std::memory_order_relaxed);

                    thread_init_data thread_data(
                        make_thread_function_nullary([] {}), "refused");
                    thread_id_ref_type id;
                    hpx::error_code thread_ec(hpx::throwmode::lightweight);
                    pool.create_thread(thread_data, id, thread_ec);
                    if (thread_ec)
                        refused.fetch_add(1, std::memory_order_relaxed);
                }

                pool_running.store(pool.get_state() == hpx::state::running,
                    std::memory_order_relaxed);
            });

        policies::thread_queue_init_parameters queue_init{};
        startup_test_scheduler::init_parameter_type scheduler_init(
            workers, affinity, workers, queue_init, "startup_test_scheduler");
        auto scheduler =
            std::make_unique<startup_test_scheduler>(scheduler_init);

        auto const max_count = (std::numeric_limits<std::int64_t>::max)();
        std::string const pool_name("startup_test_pool");
        detail::network_background_callback_type const network_callback{};
        thread_pool_init_parameters const pool_init(pool_name, 0,
            policies::scheduler_mode::default_, workers, 0, notifier, affinity,
            network_callback, 0, max_count, max_count);
        pool_type pool(std::move(scheduler), pool_init);
        pool_ptr.store(&pool, std::memory_order_release);

        std::mutex mutex;
        std::unique_lock<std::mutex> lock(mutex);
        HPX_TEST(pool.run(lock, workers));

        HPX_TEST(others_ready.load(std::memory_order_relaxed));
        HPX_TEST(!pool_running.load(std::memory_order_relaxed));
        HPX_TEST_EQ(refused.load(std::memory_order_relaxed), 2 * workers);
        HPX_TEST(pool.get_state() == hpx::state::running);

        pool.stop(lock);
    }
}    // namespace

int main()
{
    auto const& topology = hpx::threads::create_topology();
#if defined(__APPLE__)
    auto const available_pus = topology.get_number_of_pus();
#else
    auto const available_pus = hpx::threads::count(topology.get_cpubind_mask());
#endif
    if (available_pus < workers)
    {
        std::cout << "thread_pool_startup requires four available PUs\n";
        return 0;
    }

    test_startup(2);
    test_startup(0);
    test_startup(workers);
    test_running_only_with_all_workers();
    return hpx::util::report_errors();
}
