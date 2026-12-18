//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A normal priority thread created at once (register_thread, as for a
// continuation) without a hint goes to a queue picked round-robin, but not to
// one that already holds hpx.thread_queue.cached_threads_count threads while
// the creating worker's queue holds fewer. A bound thread created the same way
// keeps round-robin placement, and so does a normal priority one when
// cached_threads_count is 0.
//
// Worker 0 is kept busy while short tasks on worker 1 each create such a
// thread; the busy thread then counts the pending threads on its own queues.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

// hpx.thread_queue.cached_threads_count unless given on the command line
constexpr std::int64_t default_cached_threads = 64;
constexpr std::int64_t num_tasks = 1000;
// tasks creating a bound thread instead, staged after the num_tasks ones
constexpr std::int64_t num_bound_tasks = 100;
constexpr std::int64_t num_all_tasks = num_tasks + num_bound_tasks;

constexpr std::chrono::seconds timeout(10);

struct shared_state
{
    std::atomic<bool> busy_started{false};
    std::atomic<std::int64_t> created{0};
    std::atomic<std::int64_t> ran{0};
    std::int64_t pending_on_busy = -1;
    std::int64_t pending_bound_on_busy = -1;
};

// Stages task i on worker 1 (register_work, as for hpx::async). It creates one
// thread at once without a hint, the way a finished task creates its
// continuation, and then stages task i + 1. With one staged task at a time,
// worker 1's queue stays short whatever the add-new batch settings.
void stage(std::shared_ptr<shared_state> const& state, std::int64_t const i)
{
    hpx::threads::thread_init_data task(
        hpx::threads::make_thread_function_nullary([state, i] {
            hpx::threads::thread_init_data data(
                hpx::threads::make_thread_function_nullary(
                    [state] { ++state->ran; }),
                "run_now_placement",
                i < num_tasks ? hpx::threads::thread_priority::normal :
                                hpx::threads::thread_priority::bound,
                hpx::threads::thread_schedule_hint());
            hpx::threads::register_thread(data);
            ++state->created;
            if (i + 1 != num_all_tasks)
            {
                stage(state, i + 1);
            }
        }),
        "run_now_placement_task", hpx::threads::thread_priority::normal,
        hpx::threads::thread_schedule_hint(1));
    hpx::threads::register_work(task);
}

// Has to run on worker 1.
void run_case_impl()
{
    HPX_TEST_EQ(hpx::get_worker_thread_num(), std::size_t(1));

    std::int64_t const cached_threads = std::stoll(
        hpx::get_config_entry("hpx.thread_queue.cached_threads_count", "-1"));

    auto state = std::make_shared<shared_state>();
    hpx::threads::thread_pool_base* pool = hpx::this_thread::get_pool();

    // bound threads are never stolen, so this keeps worker 0 busy until all
    // threads are created; it then counts the pending threads on its queues
    auto const policy0_bound =
        hpx::launch::task_policy(hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(0));

    hpx::future<void> busy = hpx::async(policy0_bound, [state, pool] {
        HPX_TEST_EQ(hpx::get_worker_thread_num(), std::size_t(0));
        state->busy_started = true;
        auto const deadline = std::chrono::steady_clock::now() + timeout;
        while (state->created.load() != num_all_tasks &&
            std::chrono::steady_clock::now() < deadline)
        {
        }
        // a count taken before all threads exist would not test placement
        HPX_TEST_EQ(state->created.load(), num_all_tasks);
        state->pending_on_busy =
            pool->get_thread_count(hpx::threads::thread_schedule_state::pending,
                hpx::threads::thread_priority::normal, 0, false);
        state->pending_bound_on_busy =
            pool->get_thread_count(hpx::threads::thread_schedule_state::pending,
                hpx::threads::thread_priority::bound, 0, false);
    });

    // the busy thread is running once it has set the flag; until then this
    // blocks the OS thread, as a suspended thread could be resumed on worker 0
    while (!state->busy_started.load())
        std::this_thread::yield();

    // the bound threads come last, when worker 0's normal queue holds at
    // least cached_threads_count threads
    stage(state, 0);

    // worker 1 runs the tasks (and the threads they put on its queue) once
    // this thread waits
    busy.get();

    std::cout << "pending threads on the busy worker's queue: "
              << state->pending_on_busy << " (of " << num_tasks
              << " created, cached_threads_count " << cached_threads
              << "), bound: " << state->pending_bound_on_busy << " (of "
              << num_bound_tasks << " created)\n";

    if (cached_threads != 0)
    {
        // A thread moves only while worker 1's queue holds fewer, and that
        // count includes terminated threads not yet cleaned up, so a small
        // cache allows more. Without the fix about half of them are here.
        HPX_TEST_LTE(std::int64_t(0), state->pending_on_busy);
        HPX_TEST_LTE(state->pending_on_busy,
            (std::max) (cached_threads, num_tasks / 10));
    }
    else
    {
        // with no cache every stack is freed, so round-robin is kept
        HPX_TEST_LTE(num_tasks / 4, state->pending_on_busy);
        HPX_TEST_LTE(state->pending_on_busy, num_tasks);
    }

    // round-robin puts about half of the bound threads there
    HPX_TEST_LTE(num_bound_tasks / 4, state->pending_bound_on_busy);
    HPX_TEST_LTE(state->pending_bound_on_busy, num_bound_tasks);

    auto const deadline = std::chrono::steady_clock::now() + timeout;
    while (state->ran.load() != num_all_tasks &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::yield();
    }
    HPX_TEST_EQ(state->ran.load(), num_all_tasks);
}

int hpx_main()
{
    if (hpx::get_os_thread_count() < 2)
    {
        std::cerr << "[SKIP] test requires >= 2 threads\n";
        return hpx::local::finalize();
    }

    auto const policy1_bound =
        hpx::launch::task_policy(hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(1));
    hpx::async(policy1_bound, run_case_impl).get();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("scheduler",
        hpx::program_options::value<std::string>()->default_value("fifo"),
        "fifo | tuned (instead of --hpx:queuing, which may be given by "
        "HPX_WITH_TESTS_COMMAND_LINE as well)");

    hpx::local::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = {"hpx.thread_queue.cached_threads_count!=" +
        std::to_string(default_cached_threads)};
    init_args.rp_callback = [](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const& vm) {
        using hpx::threads::policies::scheduler_mode;

        // Worker 1 would otherwise steal the busy worker's normal priority
        // threads whenever it runs out of work, so that the counts depend on
        // timing, not only on placement.
        rp.create_thread_pool("default",
            vm["scheduler"].as<std::string>() == "tuned" ?
                hpx::resource::scheduling_policy::local_priority_tuned_fifo :
                hpx::resource::scheduling_policy::local_priority_fifo,
            scheduler_mode(scheduler_mode::default_ &
                ~(scheduler_mode::enable_stealing |
                    scheduler_mode::enable_stealing_numa)));
    };

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
