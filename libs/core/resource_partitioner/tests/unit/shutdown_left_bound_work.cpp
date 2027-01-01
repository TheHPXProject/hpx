//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test verifies that the workers of a stopping pool leave their
// scheduling loops together. Bound tasks wait on two of three workers, not on
// the last one, which has nothing to do, but must not leave: a bound task
// scheduled on it later has to run there, before and after it waits. The same
// holds for the other workers once their tasks have ended. All of them go on
// with the background work meanwhile, as a task may wait for that of any worker.

#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/semaphore.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {

    constexpr std::size_t num_workers = 3;
    constexpr std::size_t no_worker = static_cast<std::size_t>(-1);

    char const* scheduler_name = "";

    // how often each worker of the pool has done background work
    std::array<std::atomic<std::size_t>, num_workers> background_work_done;

    bool background_work(std::size_t)
    {
        std::size_t const worker = hpx::get_local_worker_thread_num();
        if (worker < num_workers)
        {
            background_work_done[worker].fetch_add(
                1, std::memory_order_relaxed);
        }
        return false;
    }

    // a bound task that waits, and the worker it runs on before and after
    struct waiting_task
    {
        std::atomic<std::size_t> before{no_worker};
        std::atomic<std::size_t> after{no_worker};
        hpx::counting_semaphore<> go_on{0};

        void operator()()
        {
            before.store(
                hpx::get_local_worker_thread_num(), std::memory_order_release);
            go_on.acquire();
            after.store(
                hpx::get_local_worker_thread_num(), std::memory_order_release);
        }
    };

    template <typename F>
    bool yield_until(F&& f)
    {
        auto const until =
            std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!f())
        {
            if (std::chrono::steady_clock::now() > until)
                return false;
            hpx::this_thread::yield();
        }
        return true;
    }

    bool has_started(waiting_task const& t)
    {
        return yield_until([&] {
            return t.before.load(std::memory_order_acquire) != no_worker;
        });
    }

    bool has_ended(waiting_task const& t)
    {
        return yield_until([&] {
            return t.after.load(std::memory_order_acquire) != no_worker;
        });
    }

    // whether each worker does background work from now on
    bool all_do_background_work()
    {
        for (std::atomic<std::size_t>& done : background_work_done)
            done.store(0, std::memory_order_relaxed);

        return yield_until([] {
            return std::all_of(background_work_done.begin(),
                background_work_done.end(),
                [](std::atomic<std::size_t> const& done) {
                    return done.load(std::memory_order_relaxed) >= 10;
                });
        });
    }

    // A task that didn't end refers to local variables of hpx_main and keeps
    // the pool busy, so the runtime would never shut down: end the test here if
    // something it relies on went wrong.
    void enforce(bool const ok, char const* what)
    {
        HPX_TEST_MSG(ok, scheduler_name);
        if (!ok)
        {
            std::cerr << scheduler_name << ": " << what << "\n";
            std::_Exit(hpx::util::report_errors());
        }
    }

    void post_task(hpx::threads::thread_pool_base* pool,
        hpx::threads::thread_priority const priority, std::size_t const worker,
        hpx::function<void()> f)
    {
        hpx::execution::parallel_executor exec(pool, priority,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(worker)));
        hpx::post(exec, HPX_MOVE(f));
    }
}    // namespace

int hpx_main()
{
    auto* pool = &hpx::resource::get_thread_pool("work");
    if (pool->get_os_thread_count() != num_workers)
    {
        std::cout << "this test needs four threads, skipped\n";
        return hpx::local::finalize();
    }

    auto const post_bound = [pool](waiting_task& t, std::size_t const worker) {
        post_task(
            pool, hpx::threads::thread_priority::bound, worker, [&t] { t(); });
    };

    // gives the workers without tasks the time to leave, which they must not do
    auto const all_stay = [pool] {
        auto const until =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (std::chrono::steady_clock::now() < until)
            hpx::this_thread::yield();

        for (std::size_t i = 0; i != num_workers; ++i)
        {
            if (pool->get_state(i) == hpx::state::stopped)
                return false;
        }
        return true;
    };

    // the last worker has nothing to do
    constexpr std::size_t idle_worker = num_workers - 1;
    std::array<waiting_task, num_workers - 1> own;
    for (std::size_t i = 0; i != own.size(); ++i)
    {
        post_bound(own[i], i);
        enforce(has_started(own[i]), "a waiting task didn't start");
        HPX_TEST_EQ(own[i].before.load(std::memory_order_acquire), i);
    }

    {
        std::mutex mtx;
        std::unique_lock<std::mutex> l(mtx);
        pool->stop(l, false);
    }
    HPX_TEST_MSG(all_stay(), scheduler_name);
    HPX_TEST_MSG(all_do_background_work(), scheduler_name);

    // the idle worker runs what is scheduled there
    waiting_task late;
    post_bound(late, idle_worker);
    enforce(has_started(late), "the task on the idle worker was not run");
    HPX_TEST_EQ(late.before.load(std::memory_order_acquire), idle_worker);

    // now the others have nothing to do
    for (std::size_t i = 0; i != own.size(); ++i)
    {
        own[i].go_on.release();
        enforce(has_ended(own[i]), "a waiting task didn't go on");
        HPX_TEST_EQ(own[i].after.load(std::memory_order_acquire), i);
    }
    HPX_TEST_MSG(all_stay(), scheduler_name);
    HPX_TEST_MSG(all_do_background_work(), scheduler_name);

    late.go_on.release();
    enforce(has_ended(late), "the task on the idle worker didn't go on");
    HPX_TEST_EQ(late.after.load(std::memory_order_acquire), idle_worker);

    return hpx::local::finalize();
}

void test_scheduler(int argc, char* argv[],
    hpx::resource::scheduling_policy const scheduler, char const* name)
{
    scheduler_name = name;

    hpx::local::init_params init_args;
    init_args.cfg = {"hpx.os_threads=4"};
    init_args.rp_callback = [scheduler](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("work", scheduler,
            hpx::threads::policies::scheduler_mode::default_, background_work);

        // the tests may be limited to fewer threads, one has to be left for the
        // default pool
        std::size_t const to_add =
            rp.get_number_requested_threads() > num_workers ? num_workers : 1;
        std::size_t added = 0;
        for (hpx::resource::numa_domain const& d : rp.numa_domains())
        {
            for (hpx::resource::core const& c : d.cores())
            {
                for (hpx::resource::pu const& p : c.pus())
                {
                    if (added != to_add)
                    {
                        rp.add_resource(p, "work");
                        ++added;
                    }
                }
            }
        }
    };

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
}

int main(int argc, char* argv[])
{
    using hpx::resource::scheduling_policy;

    // the schedulers with queues for bound tasks
    std::vector<std::pair<scheduling_policy, char const*>> const schedulers = {
        {scheduling_policy::local_priority_fifo, "local_priority_fifo"},
        {scheduling_policy::static_priority, "static_priority"},
        {scheduling_policy::shared_priority, "shared_priority"},
#if defined(HPX_HAVE_WORK_REQUESTING_SCHEDULERS)
        {scheduling_policy::local_workrequesting_fifo,
            "local_workrequesting_fifo"},
        {scheduling_policy::local_workrequesting_mc, "local_workrequesting_mc"},
#endif
    };

    // with less hardware than that the pool can't get its workers
    if (hpx::threads::hardware_concurrency() <= num_workers)
        return hpx::util::report_errors();

    for (auto const& [scheduler, name] : schedulers)
        test_scheduler(argc, argv, scheduler, name);

    return hpx::util::report_errors();
}
