//  Copyright (c) 2026 Shivansh Singh
//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// scheduled_thread_pool::get_scheduler_utilization() divides by the number of
// running workers. This test verifies that it returns 0 instead of dividing by
// zero while no worker runs (before run() and after stop()), and that it
// returns a valid percentage while the pool is running.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/topology.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>

int main()
{
    using sched_type = hpx::threads::policies::local_priority_queue_scheduler<>;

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
    // The parameter object must own both temporary constructor arguments.
    hpx::threads::thread_pool_init_parameters thread_pool_init("my_pool", 0,
        hpx::threads::policies::scheduler_mode::default_, num_threads, 0,
        notifier, ad, hpx::threads::detail::network_background_callback_type{},
        0, (std::numeric_limits<std::int64_t>::max)(),
        (std::numeric_limits<std::int64_t>::max)());
    HPX_TEST_EQ(thread_pool_init.name_, "my_pool");
    HPX_TEST(thread_pool_init.network_background_callback_.empty());

    std::unique_ptr<sched_type> scheduler{new sched_type(scheduler_init)};
    hpx::threads::detail::scheduled_thread_pool<sched_type> pool{
        std::move(scheduler), thread_pool_init};

    // no worker runs before run()
    HPX_TEST_EQ(pool.get_scheduler_utilization(), std::int64_t(0));

    std::mutex m;
    std::unique_lock<std::mutex> l(m);
    pool.run(l, num_threads);

    // while the pool is running the value is a percentage
    std::int64_t const running = pool.get_scheduler_utilization();
    HPX_TEST_LTE(std::int64_t(0), running);
    HPX_TEST_LTE(running, std::int64_t(100));

    // a task sees its own worker as active
    std::atomic<std::int64_t> in_task(-1);
    hpx::post(hpx::execution::parallel_executor{&pool},
        [&] { in_task = pool.get_scheduler_utilization(); });

    // stop() waits for the posted task
    pool.stop(l, true);

    HPX_TEST_LT(std::int64_t(0), in_task.load());
    HPX_TEST_LTE(in_task.load(), std::int64_t(100));

    // no worker runs after stop()
    HPX_TEST_EQ(pool.get_scheduler_utilization(), std::int64_t(0));

    return hpx::util::report_errors();
}
