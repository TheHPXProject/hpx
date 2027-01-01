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
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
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
    return hpx::util::report_errors();
}
