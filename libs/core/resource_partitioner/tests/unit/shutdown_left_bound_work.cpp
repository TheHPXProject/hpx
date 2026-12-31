//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test verifies that a bound task scheduled during shutdown on the queue
// of a worker that has already left its scheduling loop stays on the worker
// that has fetched it. Two workers of a pool have to stay, as each of them has
// a waiting bound task, the third one has left. One of the two fetches the
// task and runs it until it waits. Then this worker's own task ends: the
// worker must not leave nevertheless, or the other one would go on with the
// fetched task.
//
// A worker of a stopping pool must also run all of its threads in turn: a bound
// task that waits by yielding for a normal task of the same worker must not
// keep that one from running.

#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/semaphore.hpp>
#include <hpx/thread.hpp>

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

    // A normal task yields until a bound task runs, which then yields until the
    // normal task has ended. The normal task must get its turn, although a
    // scheduler prefers bound tasks. None of the tasks gives up, the checks end
    // the test if this takes too long.
    void run_beside_yielding_bound_task(hpx::threads::thread_pool_base* pool,
        std::size_t const normal_worker, std::size_t const bound_worker)
    {
        std::atomic<bool> normal_started{false};
        std::atomic<bool> normal_ended{false};
        std::atomic<bool> bound_started{false};
        std::atomic<bool> bound_ended{false};

        auto const is_set = [](std::atomic<bool> const& flag) {
            return yield_until(
                [&] { return flag.load(std::memory_order_acquire); });
        };

        post_task(
            pool, hpx::threads::thread_priority::normal, normal_worker, [&] {
                normal_started.store(true, std::memory_order_release);
                while (!bound_started.load(std::memory_order_acquire))
                    hpx::this_thread::yield();
                normal_ended.store(true, std::memory_order_release);
            });
        enforce(is_set(normal_started), "the normal task didn't start");

        post_task(
            pool, hpx::threads::thread_priority::bound, bound_worker, [&] {
                bound_started.store(true, std::memory_order_release);
                while (!normal_ended.load(std::memory_order_acquire))
                    hpx::this_thread::yield();
                bound_ended.store(true, std::memory_order_release);
            });
        enforce(is_set(bound_started), "the yielding bound task was not run");
        enforce(is_set(normal_ended),
            "the normal task didn't go on beside a yielding bound task");
        enforce(is_set(bound_ended), "the yielding bound task didn't end");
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

    // the workers 0 and 1 have to stay, worker 2 leaves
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
    enforce(yield_until([pool] {
        return pool->get_state(num_workers - 1) == hpx::state::stopped;
    }),
        "the worker without a task didn't leave");

    // a worker runs its threads in turn even if it has fetched nothing yet
    run_beside_yielding_bound_task(pool, 0, 0);

    // one of the workers that stay fetches this task
    waiting_task left;
    post_bound(left, num_workers - 1);
    enforce(has_started(left), "the task left was not run");

    // now this worker has no task of its own anymore
    std::size_t const worker = left.before.load(std::memory_order_acquire);
    enforce(worker < own.size(), "a worker that has left ran the task");
    own[worker].go_on.release();
    enforce(has_ended(own[worker]), "the waiting task didn't go on");

    // give it the time to leave, which it must not do
    auto const until =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
    while (std::chrono::steady_clock::now() < until)
        hpx::this_thread::yield();
    HPX_TEST_MSG(
        pool->get_state(worker) != hpx::state::stopped, scheduler_name);

    // the other worker leaves, this one stays for the task it has fetched
    own[1 - worker].go_on.release();
    enforce(has_ended(own[1 - worker]), "the other waiting task didn't go on");
    enforce(yield_until([pool, worker] {
        return pool->get_state(1 - worker) == hpx::state::stopped;
    }),
        "the other worker didn't leave");

    // The normal task runs on this worker already, the bound task is fetched
    // and yields until the normal task has ended.
    run_beside_yielding_bound_task(pool, worker, num_workers - 1);

    left.go_on.release();
    enforce(has_ended(left), "the task left didn't go on");
    HPX_TEST_EQ(left.after.load(std::memory_order_acquire), worker);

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
        rp.create_thread_pool("work", scheduler);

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
