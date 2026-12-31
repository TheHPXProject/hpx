//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Divyanshi Talreja
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test verifies that work scheduled during shutdown on the queue of a
// worker that has already left its scheduling loop is still run. A task on one
// worker of a pool waits until the pool is stopping and the other worker has
// left, then schedules a normal and a bound task on the queues of that worker
// and a low priority task (which some schedulers run only on the worker that
// has left). For shared-priority scheduling, it also stages a high-priority
// task on a queue whose owning worker has left. The last worker runs them, or
// the pool never becomes idle and the runtime waits for them forever at exit.
// It also has to run them while a task of its own waits for one of them, and a
// worker with a bound task that waits must not leave. The static scheduler
// never steals: it has to put the tasks on the queue of the producer's worker
// instead. The test runs once for each scheduler.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/semaphore.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {

    constexpr auto timeout = std::chrono::seconds(10);

    std::atomic<bool> producer_started(false);
    std::atomic<bool> producer_done(false);
    std::atomic<int> left_work_done(0);
    char const* scheduler_name = "";
    bool shared_high_priority = false;
    std::int16_t producer_worker = 0;

    // false for the schedulers that treat bound tasks as normal ones
    bool has_bound_queues = false;
    constexpr std::size_t no_worker = static_cast<std::size_t>(-1);
    std::atomic<std::size_t> waiting_worker(no_worker);
    hpx::counting_semaphore<> release_waiting_task(0);

    template <typename F>
    bool yield_until(F&& f, std::chrono::seconds const limit = timeout)
    {
        auto const until = std::chrono::steady_clock::now() + limit;
        while (!f())
        {
            if (std::chrono::steady_clock::now() > until)
                return false;
            hpx::this_thread::yield();
        }
        return true;
    }

    // completes a future from a polling function, once the worker has polled
    // for a while
    struct poll_data
    {
        int polls = 0;
        hpx::promise<void> polled;
    };

    hpx::threads::policies::detail::polling_status complete_after_some_polls(
        void* context)
    {
        // only the last worker of the pool is left to call this
        auto* data = static_cast<poll_data*>(context);
        if (++data->polls == 10)
            data->polled.set_value();
        return hpx::threads::policies::detail::polling_status::idle;
    }

    // Waits on the other worker of the pool while the pool stops. That worker
    // is the only one that may go on with a bound thread, so it has to stay.
    void waiting_task()
    {
        std::size_t const worker = hpx::get_local_worker_thread_num();
        waiting_worker.store(worker, std::memory_order_release);
        release_waiting_task.acquire();
        HPX_TEST_MSG(
            !has_bound_queues || worker == hpx::get_local_worker_thread_num(),
            scheduler_name);
    }

    // Runs on one worker of the pool "work", on producer_worker if the
    // scheduler keeps a bound task there. Once the pool is stopping, the
    // workers no longer steal, and the other worker leaves its scheduling loop
    // as soon as its own queues are empty and the waiting task is done. This
    // task keeps its own worker in the loop until then (it yields, so it is on
    // that worker's queue). Then it schedules a normal and a bound task on the
    // queues of the worker that has left and a low priority task, first without
    // waiting for them, then waiting in different ways.
    // Worker 1 is the last worker of the pool, the one that converts or runs
    // the low priority tasks in some schedulers.
    void producer(hpx::threads::thread_pool_base* pool)
    {
        producer_started = true;

        // the worker with the waiting task stays although it has nothing to do
        HPX_TEST(yield_until([&] {
            return pool->get_state(0) >= hpx::state::stopping &&
                pool->get_state(1) >= hpx::state::stopping;
        }));
        auto const until =
            std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (std::chrono::steady_clock::now() < until)
            hpx::this_thread::yield();
        HPX_TEST_MSG(!has_bound_queues ||
                pool->get_state(waiting_worker.load(
                    std::memory_order_acquire)) != hpx::state::stopped,
            scheduler_name);
        release_waiting_task.release();

        // once the pool is stopping this task can't migrate anymore
        std::size_t other = 1;
        bool const other_left = yield_until([&] {
            other = 1 - hpx::get_local_worker_thread_num();
            return pool->get_state(other) == hpx::state::stopped;
        });
        HPX_TEST(other_left);
        if (!other_left)
            return;

        hpx::execution::parallel_executor exec(pool,
            hpx::threads::thread_priority::normal,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(other)));
        hpx::post(exec, [] { ++left_work_done; });

        hpx::execution::parallel_executor bound_exec(pool,
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(other)));
        hpx::post(bound_exec, [] { ++left_work_done; });

        hpx::execution::parallel_executor low_exec(
            pool, hpx::threads::thread_priority::low);
        hpx::post(low_exec, [] { ++left_work_done; });

        if (shared_high_priority)
        {
            hpx::threads::thread_init_data high_data;
            high_data.priority = hpx::threads::thread_priority::high;
            high_data.schedulehint = hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(other));
            high_data.func = [](hpx::threads::thread_restart_state) {
                ++left_work_done;
                return hpx::threads::thread_result_type{
                    hpx::threads::thread_schedule_state::terminated, {}};
            };
            high_data.scheduler_base = pool->get_scheduler();
            high_data.scheduler_base->create_thread(
                high_data, nullptr, hpx::throws);
        }

        // The same while this task waits for each of them. It keeps its worker
        // from leaving, so that worker never is the last one that takes over.
        auto const done = [](hpx::future<void> f) {
            return f.wait_for(timeout) == hpx::future_status::ready;
        };
        HPX_TEST_MSG(done(hpx::async(exec, [] {})), scheduler_name);
        HPX_TEST_MSG(done(hpx::async(bound_exec, [] {})), scheduler_name);
        HPX_TEST_MSG(done(hpx::async(low_exec, [] {})), scheduler_name);

        // and while it never suspends, so that its worker never is idle (a
        // normal task wouldn't get a turn, bound ones run first)
        hpx::future<void> f = hpx::async(bound_exec, [] {});
        HPX_TEST_MSG(yield_until([&] { return f.is_ready(); }), scheduler_name);

        // the same with several tasks that wait, so that the queue of their
        // worker is never empty
        std::atomic<bool> ran(false);
        auto const wait_until_ran = [&ran] {
            return yield_until(
                [&ran] { return ran.load(std::memory_order_acquire); });
        };
        hpx::execution::parallel_executor own_exec(pool,
            hpx::threads::thread_priority::normal,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(1 - other)));
        hpx::future<bool> waiting1 = hpx::async(own_exec, wait_until_ran);
        hpx::future<bool> waiting2 = hpx::async(own_exec, wait_until_ran);
        hpx::post(exec, [&ran] { ran.store(true, std::memory_order_release); });
        HPX_TEST_MSG(waiting1.get(), scheduler_name);
        HPX_TEST_MSG(waiting2.get(), scheduler_name);

        // a worker that waits this way still calls the polling functions
        poll_data data;
        hpx::threads::policies::detail::polling_function const poll{
            &complete_after_some_polls, nullptr, &data};
        auto* scheduler = pool->get_scheduler();
        scheduler->add_polling_function(&poll);
        HPX_TEST_MSG(done(data.polled.get_future()), scheduler_name);
        scheduler->remove_polling_function(&poll);

        producer_done = true;
    }
}    // namespace

int hpx_main()
{
    auto* pool = &hpx::resource::get_thread_pool("work");

    hpx::execution::parallel_executor exec(pool,
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(producer_worker));
    hpx::post(exec, &producer, pool);

    hpx::execution::parallel_executor other_exec(pool,
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(
            static_cast<std::int16_t>(1 - producer_worker)));
    hpx::post(other_exec, &waiting_task);

    // stop the pool only once both tasks run: a stopping worker doesn't run
    // new tasks of other workers
    HPX_TEST(yield_until([] {
        return producer_started.load(std::memory_order_acquire) &&
            waiting_worker.load(std::memory_order_acquire) != no_worker;
    }));

    {
        std::mutex mtx;
        std::unique_lock<std::mutex> l(mtx);
        pool->stop(l, false);
    }

    int const expected = shared_high_priority ? 4 : 3;
    bool const done = yield_until(
        [expected] {
            return producer_done.load() && left_work_done.load() == expected;
        },
        6 * timeout);
    HPX_TEST(done);

    if (!done)
    {
        // the task left on the queue keeps the pool busy, so the runtime
        // would never shut down
        std::cerr
            << scheduler_name
            << ": the tasks left on a stopped worker's queues were not run ("
            << left_work_done.load() << " of " << expected << " done)\n";
        std::_Exit(hpx::util::report_errors());
    }

    return hpx::local::finalize();
}

void test_scheduler(int argc, char* argv[],
    hpx::resource::scheduling_policy const scheduler, char const* name,
    std::int16_t const worker)
{
    producer_started = false;
    producer_done = false;
    left_work_done = 0;
    waiting_worker.store(no_worker, std::memory_order_relaxed);
    has_bound_queues = scheduler != hpx::resource::scheduling_policy::local &&
        scheduler != hpx::resource::scheduling_policy::static_;
    scheduler_name = name;
    producer_worker = worker;
    shared_high_priority =
        scheduler == hpx::resource::scheduling_policy::shared_priority;

    hpx::program_options::options_description desc(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("scheduler",
        hpx::program_options::value<std::string>()->default_value("all"),
        "run the test only for this scheduler (default: all)");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = {"hpx.os_threads=3"};

    // the default pool may have to share a PU with the pool "work", see below
    init_args.rp_mode = hpx::resource::partitioner_mode::allow_oversubscription;
    init_args.rp_callback = [scheduler](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        if (scheduler == hpx::resource::scheduling_policy::shared_priority)
        {
            using scheduler_type =
                hpx::threads::policies::shared_priority_queue_scheduler<>;
            rp.create_thread_pool("work",
                [](hpx::threads::thread_pool_init_parameters init,
                    hpx::threads::policies::thread_queue_init_parameters
                        queue_init)
                    -> std::unique_ptr<hpx::threads::thread_pool_base> {
                    scheduler_type::init_parameter_type scheduler_init(
                        init.num_threads_, {2, 1, 1}, init.affinity_data_,
                        queue_init);
                    auto scheduler =
                        std::make_unique<scheduler_type>(scheduler_init);
                    return std::make_unique<hpx::threads::detail::
                            scheduled_thread_pool<scheduler_type>>(
                        std::move(scheduler), init);
                });
        }
        else
        {
            rp.create_thread_pool("work", scheduler);
        }

        // two workers for the pool "work", the rest stays in the default pool
        std::size_t threads_added = 0;
        hpx::resource::pu const* first_pu = nullptr;
        for (hpx::resource::numa_domain const& d : rp.numa_domains())
        {
            for (hpx::resource::core const& c : d.cores())
            {
                for (hpx::resource::pu const& p : c.pus())
                {
                    if (threads_added < 2)
                    {
                        if (first_pu == nullptr)
                        {
                            first_pu = &p;
                        }
                        rp.add_resource(p, "work");
                        ++threads_added;
                    }
                }
            }
        }

        // with only two threads (the tests may be limited to two threads per
        // locality, see HPX_WITH_TESTS_MAX_THREADS_PER_LOCALITY) no PU is
        // left for the default pool, let it share the first PU of "work"
        if (rp.get_number_requested_threads() < 3 && first_pu != nullptr)
        {
            rp.add_resource(*first_pu, "default");
        }
    };

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
}

int main(int argc, char* argv[])
{
    using hpx::resource::scheduling_policy;
    std::vector<std::pair<scheduling_policy, char const*>> const schedulers = {
        {scheduling_policy::local, "local"},
        {scheduling_policy::local_priority_fifo, "local_priority_fifo"},
        {scheduling_policy::local_priority_fifo_double,
            "local_priority_fifo_double"},
        {scheduling_policy::local_priority_tuned_fifo,
            "local_priority_tuned_fifo"},
#if defined(HPX_HAVE_CXX11_STD_ATOMIC_128BIT)
        {scheduling_policy::local_priority_lifo, "local_priority_lifo"},
        {scheduling_policy::abp_priority_fifo, "abp_priority_fifo"},
        {scheduling_policy::abp_priority_lifo, "abp_priority_lifo"},
#endif
        {scheduling_policy::static_, "static"},
        {scheduling_policy::static_priority, "static_priority"},
        {scheduling_policy::shared_priority, "shared_priority"},
#if defined(HPX_HAVE_WORK_REQUESTING_SCHEDULERS)
        {scheduling_policy::local_workrequesting_fifo,
            "local_workrequesting_fifo"},
#if defined(HPX_HAVE_CXX11_STD_ATOMIC_128BIT)
        {scheduling_policy::local_workrequesting_lifo,
            "local_workrequesting_lifo"},
#endif
        {scheduling_policy::local_workrequesting_mc, "local_workrequesting_mc"},
#endif
    };

    // --scheduler=<name> runs only that scheduler
    std::string only;
    for (int i = 1; i < argc; ++i)
    {
        std::string const arg(argv[i]);
        if (arg.rfind("--scheduler=", 0) == 0)
            only = arg.substr(12);
    }

    bool found = false;
    for (auto const& [scheduler, name] : schedulers)
    {
        if (only.empty() || only == "all" || only == name)
        {
            // The producer runs on each of the two workers in turn: the last
            // worker is special, it handles the low priority tasks. The tasks
            // for shared-priority scheduling need it on worker 1.
            if (scheduler != scheduling_policy::shared_priority)
                test_scheduler(argc, argv, scheduler, name, 0);
            test_scheduler(argc, argv, scheduler, name, 1);
            found = true;
        }
    }

    // a scheduler that is not available in this build is an error
    HPX_TEST_MSG(found, "unknown scheduler: " + only);

    return hpx::util::report_errors();
}
