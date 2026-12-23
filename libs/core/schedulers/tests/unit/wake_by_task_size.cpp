//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The local priority queue scheduler wakes up at most one sleeping worker for
// a new nano or small task: the worker it was placed on, if that sleeps, or,
// for a task a worker placed on itself, another one if no idle worker spins. A
// task that round-robin placement put on the creating worker wakes up one
// sleeping worker.
//
// The test lets the workers go to sleep, then creates nano and small tasks in
// each of these ways and checks that all of them run, also while the worker
// that created them stays busy without yielding, so that only other workers
// can run them. It does so for the local priority queue scheduler and for its
// tuned variant, which decides the same way for sized tasks with the default
// settings, and also applies the rules to unsized tasks and to tasks made
// pending again; those are tested too. The first part also runs for the tuned
// work-requesting scheduler. The ctest variant sets hpx.min_idle_backoff_time
// to 0: idle workers never spin.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

constexpr std::chrono::seconds timeout(10);

// a few tasks, and a burst
constexpr std::size_t few_tasks = 3;
constexpr std::size_t many_tasks = 100;

// let the idle workers go to sleep (hpx.max_idle_loop_count is lowered in
// main)
void let_workers_sleep()
{
    hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
}

template <typename F>
void post_to(std::size_t const worker, F&& f)
{
    hpx::execution::parallel_executor exec(
        hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(worker)));
    hpx::post(exec, std::forward<F>(f));
}

// Tasks placed on other workers wake up the one they were placed on.
void test_placed_on_other_workers(std::size_t const num_tasks)
{
    let_workers_sleep();

    std::size_t const self = hpx::get_worker_thread_num();
    std::size_t const num_workers = hpx::get_os_thread_count();

    hpx::latch done(static_cast<std::ptrdiff_t>(2 * num_tasks + 1));
    for (std::size_t i = 0; i != num_tasks; ++i)
    {
        std::size_t const target =
            (self + 1 + i % (num_workers - 1)) % num_workers;
        post_to(
            target, hpx::threads::nano_task([&done] { done.count_down(1); }));
        post_to(
            target, hpx::threads::small_task([&done] { done.count_down(1); }));
    }
    done.arrive_and_wait();
}

// Runs the tasks created by create while the calling worker stays busy and
// doesn't yield: other workers have to run all of them in time.
template <typename Create>
void run_while_busy(std::size_t const num_tasks, Create&& create)
{
    let_workers_sleep();

    auto ran = std::make_shared<std::atomic<std::size_t>>(0);
    for (std::size_t i = 0; i != num_tasks; ++i)
    {
        create([ran] { ++*ran; });
    }

    auto const deadline = std::chrono::steady_clock::now() + timeout;
    while (
        ran->load() != num_tasks && std::chrono::steady_clock::now() < deadline)
    {
    }
    HPX_TEST_EQ(ran->load(), num_tasks);
}

// Tasks the calling worker places on itself.
void test_placed_on_self_while_busy(std::size_t const num_tasks)
{
    // the calling thread may resume on another worker after the sleep in
    // run_while_busy, so the worker is looked up when the tasks are created
    run_while_busy(num_tasks, [](auto&& f) {
        post_to(hpx::get_worker_thread_num(),
            hpx::threads::small_task(std::forward<decltype(f)>(f)));
    });
    run_while_busy(num_tasks, [](auto&& f) {
        post_to(hpx::get_worker_thread_num(),
            hpx::threads::nano_task(std::forward<decltype(f)>(f)));
    });
}

// Tasks placed round-robin, some of them on the calling worker.
void test_round_robin_while_busy(std::size_t const num_tasks)
{
    run_while_busy(num_tasks, [](auto&& f) {
        hpx::post(hpx::threads::small_task(std::forward<decltype(f)>(f)));
    });
}

// Unsized tasks, which the tuned scheduler handles as small ones
// (hpx.scheduler_policy.wake_one_unsized).
void test_unsized_while_busy(std::size_t const num_tasks)
{
    run_while_busy(num_tasks, [](auto&& f) {
        post_to(hpx::get_worker_thread_num(), std::forward<decltype(f)>(f));
    });
    run_while_busy(
        num_tasks, [](auto&& f) { hpx::post(std::forward<decltype(f)>(f)); });
}

// Small and unsized tasks that wait for a future the calling worker makes
// ready, and then stays busy: other workers have to run them once they are
// pending again (the tuned scheduler decides whom to wake up for them by
// their size).
void test_resumed_while_busy(std::size_t const num_tasks)
{
    let_workers_sleep();

    hpx::promise<void> ready;
    hpx::shared_future<void> f = ready.get_future().share();
    auto waiting = std::make_shared<std::atomic<std::size_t>>(0);
    auto ran = std::make_shared<std::atomic<std::size_t>>(0);
    for (std::size_t i = 0; i != num_tasks; ++i)
    {
        auto wait = [f, waiting, ran] {
            ++*waiting;
            f.get();
            ++*ran;
        };
        if (i % 2 == 0)
        {
            hpx::post(hpx::threads::small_task(wait));
        }
        else
        {
            hpx::post(wait);
        }
    }

    // let them suspend, and the workers go to sleep again
    auto deadline = std::chrono::steady_clock::now() + timeout;
    while (waiting->load() != num_tasks &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::yield();
    }
    HPX_TEST_EQ(waiting->load(), num_tasks);
    let_workers_sleep();

    ready.set_value();
    deadline = std::chrono::steady_clock::now() + timeout;
    while (
        ran->load() != num_tasks && std::chrono::steady_clock::now() < deadline)
    {
    }
    HPX_TEST_EQ(ran->load(), num_tasks);
}

// Tasks placed on another worker that stays busy without yielding until all
// of them ran, while the calling worker doesn't yield either: the others have
// to run them. The tuned scheduler wakes up one other sleeping worker for
// medium and large ones (hpx.scheduler_policy.wake_target_only_max_size), the
// local priority queue scheduler all of them.
template <typename Annotate>
void run_on_busy_worker(std::size_t const num_tasks, Annotate&& annotate)
{
    // the calling worker and the target stay busy, so a third worker has to
    // run the tasks
    std::size_t const num_workers = hpx::get_os_thread_count();
    if (num_workers < 3)
    {
        return;
    }

    let_workers_sleep();

    std::size_t const target = (hpx::get_worker_thread_num() + 1) % num_workers;

    struct state
    {
        std::atomic<std::size_t> ran{0};
        std::atomic<bool> busy{false};
        std::atomic<bool> ran_while_busy{false};
        std::atomic<bool> done{false};
    };
    auto s = std::make_shared<state>();

    // the blocker is bound to the target, so that no other worker takes it
    // and the target stays busy; the tasks below stay stealable. Whether all
    // of them ran is recorded before the target is let go, as it could run
    // the rest itself afterwards.
    hpx::execution::parallel_executor bound(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(target)));
    hpx::post(bound, [s, num_tasks] {
        s->busy = true;
        auto const deadline = std::chrono::steady_clock::now() + timeout;
        while (s->ran.load() != num_tasks &&
            std::chrono::steady_clock::now() < deadline)
        {
        }
        s->ran_while_busy = s->ran.load() == num_tasks;
        s->done = true;
    });
    while (!s->busy.load())
    {
    }

    for (std::size_t i = 0; i != num_tasks; ++i)
    {
        post_to(target, annotate([s] { ++s->ran; }));
    }

    while (!s->done.load())
    {
    }
    HPX_TEST(s->ran_while_busy.load());
}

void test_placed_on_busy_worker(std::size_t const num_tasks)
{
    run_on_busy_worker(num_tasks, [](auto&& f) {
        return hpx::threads::medium_task(std::forward<decltype(f)>(f));
    });
    run_on_busy_worker(num_tasks, [](auto&& f) {
        return hpx::threads::large_task(std::forward<decltype(f)>(f));
    });
}

int test(bool const while_busy)
{
    for (std::size_t const num_tasks : {few_tasks, many_tasks})
    {
        test_placed_on_other_workers(num_tasks);
        if (!while_busy)
            continue;
        test_placed_on_self_while_busy(num_tasks);
        test_round_robin_while_busy(num_tasks);
        test_unsized_while_busy(num_tasks);
        test_resumed_while_busy(num_tasks);
        test_placed_on_busy_worker(num_tasks);
    }
    return 0;
}

// a busy worker of a work-requesting scheduler doesn't answer the steal
// requests of the others, they can't run its tasks
bool run_tests_while_busy = true;

int hpx_main(hpx::program_options::variables_map&)
{
    // run the test from a worker other than the first one
    auto const policy1 =
        hpx::launch::task_policy(hpx::threads::thread_priority::default_,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(1));
    hpx::async(policy1, [] { return test(run_tests_while_busy); }).get();

    return hpx::local::finalize();
}

void test_scheduler(
    int argc, char* argv[], hpx::resource::scheduling_policy const scheduler)
{
    hpx::local::init_params init_args;

    // idle workers go to sleep after a few hundred microseconds
    init_args.cfg = {"hpx.max_idle_loop_count=1000"};

    // the tested behavior is specific to the local priority queue schedulers,
    // make sure the given one is used regardless of --hpx:queuing
    init_args.rp_callback = [scheduler](hpx::resource::partitioner& rp,
                                hpx::program_options::variables_map const&) {
        rp.create_thread_pool("default", scheduler);
    };

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
}

int main(int argc, char* argv[])
{
    for (auto const scheduler :
        {hpx::resource::scheduling_policy::local_priority_fifo,
            hpx::resource::scheduling_policy::local_priority_tuned_fifo})
    {
        test_scheduler(argc, argv, scheduler);
    }
#if defined(HPX_HAVE_WORK_REQUESTING_SCHEDULERS)
    run_tests_while_busy = false;
    test_scheduler(argc, argv,
        hpx::resource::scheduling_policy::local_workrequesting_tuned_fifo);
#endif
    return hpx::util::report_errors();
}
