//  Copyright (c) 2026 Pray Karia
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/affinity.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <utility>

int hpx_main()
{
    namespace policies = hpx::threads::policies;
    constexpr std::size_t thief = 0;
    constexpr std::size_t victim = 1;

    // Drive a standalone scheduler with both queues in the same NUMA domain.
    // No runtime worker can concurrently consume either queue.
    policies::detail::affinity_data affinity;
    affinity.set_pu_nums({0, 0});
    policies::thread_queue_init_parameters const parameters(
        HPX_THREAD_QUEUE_MAX_THREAD_COUNT, 1, 1);
    policies::local_queue_scheduler<> scheduler({2, affinity, parameters});
    scheduler.set_parent_pool(&hpx::resource::get_thread_pool("default"));
    std::thread([&] {
        scheduler.on_start_thread(thief);
        scheduler.on_start_thread(victim);
    }).join();

    auto* runner = hpx::threads::get_self_id_data()->get_scheduler_base();
    std::atomic<std::size_t> finished{0};
    auto const enqueue = [&](bool staged) {
        hpx::threads::thread_init_data data(
            hpx::threads::make_thread_function_nullary([&] { ++finished; }),
            "local_queue_stealing_mode", hpx::threads::thread_priority::normal,
            hpx::threads::thread_schedule_hint(victim),
            hpx::threads::thread_stacksize::small_,
            hpx::threads::thread_schedule_state::pending, !staged, runner);
        hpx::threads::thread_id_ref_type id;
        scheduler.create_thread(data, staged ? nullptr : &id, hpx::throws);
    };

    auto const run_next = [&](std::size_t worker, bool enable_stealing) {
        hpx::threads::thread_id_ref_type id;
        if (!scheduler.get_next_thread(worker, true, id, enable_stealing))
        {
            return false;
        }
        runner->schedule_thread(
            std::move(id), hpx::threads::thread_schedule_hint(), true);
        return true;
    };

    enqueue(false);
    HPX_TEST(!run_next(thief, false));
    enqueue(false);
    HPX_TEST(run_next(thief, true));
    while (run_next(victim, false))
    {
    }

    auto const convert_staged = [&](std::size_t worker, bool enable_stealing) {
        std::int64_t idle_loop_count = 0;
        std::size_t added = 0;
        scheduler.wait_or_add_new(
            worker, true, idle_loop_count, enable_stealing, added);
        return added;
    };

    enqueue(true);
    HPX_TEST_EQ(convert_staged(thief, false), std::size_t(0));
    enqueue(true);
    HPX_TEST_NEQ(convert_staged(thief, true), std::size_t(0));
    while (run_next(thief, false))
    {
    }

    convert_staged(victim, false);
    while (run_next(victim, false))
    {
    }

    hpx::util::yield_while([&] { return finished.load() != 4; });
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool(
            "default", hpx::resource::scheduling_policy::local);
    };

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
