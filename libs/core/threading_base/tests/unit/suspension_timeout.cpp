//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The two kinds of timers that make a thread pending:
//
// - The timeout of a suspension (hpx::this_thread::suspend with a time,
//   sleep_for, a timed wait on a condition variable) is tied to that
//   suspension. Its timer wakes the thread directly, without helper threads,
//   and a timeout whose suspension has ended (the thread was woken
//   otherwise) doesn't touch the thread in a later suspension.
// - A timer set with hpx::threads::set_thread_state and a time is not tied
//   to a suspension. It runs in two helper threads (at_timer and
//   wake_timer), and it has to be aborted through the id it returns if the
//   thread is woken otherwise, or it resumes whatever suspension of the
//   thread comes next.
//
// For each: the timeout wakes the thread, the threads that exist while it
// waits, and a wake up before the timeout.
//
// Some checks hold only if this thread observes before a timer of the check
// expires. On a loaded machine it may not; such a check then runs again.
//
// A thread created suspended to run at a given time (make_ready_future_after,
// the thread of an interval_timer) waits with the timeout of the suspension
// it was created in, so it needs no helper threads either.

#include <hpx/condition_variable.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/mutex.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

using hpx::threads::thread_restart_state;
using hpx::threads::thread_schedule_state;

namespace {

    std::int64_t suspended_threads()
    {
        return hpx::threads::get_thread_count(
            hpx::threads::thread_priority::default_,
            thread_schedule_state::suspended);
    }

    hpx::chrono::steady_time_point after(std::chrono::milliseconds ms)
    {
        return hpx::chrono::steady_time_point(
            std::chrono::steady_clock::now() + ms);
    }

    void wait_for_flag(std::atomic<bool> const& flag)
    {
        while (!flag.load())
        {
            hpx::this_thread::yield();
        }
    }

    // run a check until it observed in time (it returns false if it didn't)
    template <typename F>
    void run_in_time(F observe, char const* name)
    {
        for (int attempt = 0; attempt != 10; ++attempt)
        {
            if (observe())
                return;
        }
        HPX_TEST_MSG(false, name);
    }

    bool in_time(std::chrono::steady_clock::time_point start,
        std::chrono::milliseconds timeout)
    {
        return std::chrono::steady_clock::now() - start < timeout;
    }

    // wait until the interval timer has run its function at least the given
    // number of times; a fixed sleep can't guarantee that, since on a loaded
    // machine the timer's thread may be scheduled rarely (it ran twice in
    // 200 ms in the CI failure of #8278). The deadline is only exhausted when
    // the timer genuinely can't run.
    bool wait_for_ticks(hpx::util::interval_timer const& timer,
        std::atomic<int> const& ticks, int expected)
    {
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (ticks.load() >= expected && timer.is_started())
                return true;

            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    // the timeout of a suspension

    // the timeout wakes the thread
    void test_suspension_timeout()
    {
        hpx::async(hpx::launch::task, [] {
            HPX_TEST(hpx::this_thread::suspend(after(std::chrono::milliseconds(
                         10))) == thread_restart_state::timeout);
        }).get();

        // many short timed waits, each ends with its timeout
        hpx::mutex mtx;
        hpx::condition_variable cv;
        for (int i = 0; i != 100; ++i)
        {
            std::unique_lock<hpx::mutex> lk(mtx);
            HPX_TEST(cv.wait_for(lk, std::chrono::microseconds(100)) ==
                hpx::cv_status::timeout);
        }
    }

    // while a thread sleeps, it is the only additional suspended thread
    bool test_suspension_timeout_threads()
    {
        std::int64_t const before = suspended_threads();

        auto const start = std::chrono::steady_clock::now();
        std::atomic<bool> sleeping(false);
        hpx::future<void> sleeper = hpx::async(hpx::launch::task, [&sleeping] {
            sleeping = true;
            hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
        });

        wait_for_flag(sleeping);
        hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::int64_t const suspended = suspended_threads();

        // the sleeper may have woken up already
        bool const observed = in_time(start, std::chrono::milliseconds(200));
        sleeper.get();
        if (!observed)
            return false;

        // this thread sleeps no more, the sleeper does
        HPX_TEST_EQ(suspended, before + 1);
        return true;
    }

    // a wait notified before its timeout cancels the timeout, which then
    // doesn't wake the thread later
    bool test_suspension_timeout_after_notify()
    {
        hpx::mutex mtx;
        hpx::condition_variable cv;
        bool notified = false;

        std::atomic<bool> waiting(false);
        std::atomic<bool> notified_in_time(false);
        std::atomic<bool> suspended(false);
        std::atomic<thread_restart_state> second(thread_restart_state::unknown);
        hpx::threads::thread_id_type waiter_id;

        hpx::future<void> waiter = hpx::async(hpx::launch::task, [&] {
            waiter_id = hpx::threads::get_self_id();
            {
                std::unique_lock<hpx::mutex> lk(mtx);
                waiting = true;
                notified_in_time = cv.wait_for(lk,
                    std::chrono::milliseconds(50), [&] { return notified; });
            }

            // the timeout of 50 ms of the wait above must not end this
            suspended = true;
            second =
                hpx::this_thread::suspend(thread_schedule_state::suspended);
        });

        wait_for_flag(waiting);
        {
            std::lock_guard<hpx::mutex> lk(mtx);
            notified = true;
        }
        cv.notify_one();

        wait_for_flag(suspended);

        // well after the timeout of the first wait
        hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
        HPX_TEST(second.load() == thread_restart_state::unknown);

        hpx::threads::set_thread_state(waiter_id,
            thread_schedule_state::pending, thread_restart_state::signaled);
        waiter.get();
        HPX_TEST(second.load() == thread_restart_state::signaled);

        // the notification may have come after the timeout
        return notified_in_time.load();
    }

    // a timeout that wasn't cancelled and fires after its suspension has
    // ended doesn't wake the thread in a later suspension
    void test_suspension_timeout_after_end()
    {
        std::atomic<bool> suspended(false);
        std::atomic<bool> suspended_again(false);
        std::atomic<thread_restart_state> second(thread_restart_state::unknown);
        hpx::threads::thread_id_type waiter_id;

        hpx::future<void> waiter = hpx::async(hpx::launch::task, [&] {
            waiter_id = hpx::threads::get_self_id();

            // the tag of the suspension below, which ends before the timeout
            // is set
            std::int64_t const suspension_tag =
                hpx::threads::get_self_id_data()->get_state().tag() + 1;

            suspended = true;
            HPX_TEST(
                hpx::this_thread::suspend(thread_schedule_state::suspended) ==
                thread_restart_state::signaled);

            hpx::threads::detail::suspension_timeout const timeout =
                hpx::threads::detail::suspension_timeout::set(
                    after(std::chrono::milliseconds(10)), waiter_id,
                    suspension_tag, hpx::threads::thread_priority::boost,
                    hpx::throws);

            suspended_again = true;
            second =
                hpx::this_thread::suspend(thread_schedule_state::suspended);
        });

        wait_for_flag(suspended);
        hpx::threads::set_thread_state(waiter_id,
            thread_schedule_state::pending, thread_restart_state::signaled);

        wait_for_flag(suspended_again);

        // well after the timeout
        hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
        HPX_TEST(second.load() == thread_restart_state::unknown);

        hpx::threads::set_thread_state(waiter_id,
            thread_schedule_state::pending, thread_restart_state::signaled);
        waiter.get();
        HPX_TEST(second.load() == thread_restart_state::signaled);
    }

    ///////////////////////////////////////////////////////////////////////////
    // a timer set with set_thread_state

    // the timer wakes the thread
    void test_timer()
    {
        hpx::async(hpx::launch::task, [] {
            hpx::threads::set_thread_state(hpx::threads::get_self_id(),
                after(std::chrono::milliseconds(10)));
            HPX_TEST(
                hpx::this_thread::suspend(thread_schedule_state::suspended) ==
                thread_restart_state::timeout);
        }).get();
    }

    // while a thread waits for its timer, the timer's two helper threads
    // (at_timer and wake_timer) are suspended as well
    bool test_timer_threads()
    {
        std::int64_t const before = suspended_threads();

        auto const start = std::chrono::steady_clock::now();
        std::atomic<bool> started(false);
        std::atomic<bool> waiting(false);
        hpx::future<void> sleeper =
            hpx::async(hpx::launch::task, [&started, &waiting] {
                hpx::threads::set_thread_state(hpx::threads::get_self_id(),
                    after(std::chrono::milliseconds(200)), &started);
                waiting = true;
                HPX_TEST(hpx::this_thread::suspend(
                             thread_schedule_state::suspended) ==
                    thread_restart_state::timeout);
            });

        wait_for_flag(waiting);
        wait_for_flag(started);
        hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
        std::int64_t const suspended = suspended_threads();

        // the timer may have fired already
        bool const observed = in_time(start, std::chrono::milliseconds(200));
        sleeper.get();
        if (!observed)
            return false;

        HPX_TEST_EQ(suspended, before + 3);
        return true;
    }

    // a thread woken before its timer aborts the timer, which then doesn't
    // wake it in a later suspension
    bool test_timer_aborted()
    {
        std::atomic<bool> suspended(false);
        std::atomic<bool> signaled(false);
        std::atomic<bool> suspended_again(false);
        std::atomic<bool> too_late(false);
        std::atomic<thread_restart_state> second(thread_restart_state::unknown);
        hpx::threads::thread_id_type waiter_id;

        hpx::future<void> waiter = hpx::async(hpx::launch::task, [&] {
            waiter_id = hpx::threads::get_self_id();

            constexpr std::chrono::milliseconds timeout(50);
            auto const start = std::chrono::steady_clock::now();
            std::atomic<bool> started(false);
            hpx::threads::thread_id_ref_type const timer =
                hpx::threads::set_thread_state(
                    waiter_id, after(timeout), &started);

            suspended = true;
            thread_restart_state const first =
                hpx::this_thread::suspend(thread_schedule_state::suspended);

            // woken before the timer: abort it
            wait_for_flag(started);
            if (first == thread_restart_state::signaled)
            {
                hpx::threads::set_thread_state(timer.noref(),
                    thread_schedule_state::pending,
                    thread_restart_state::abort);
            }

            // The timer may have fired before it was aborted, or even before
            // this thread was woken. Don't suspend again then, the timer could
            // end that suspension.
            if (!in_time(start, timeout))
            {
                // the other thread still uses the id of this one
                wait_for_flag(signaled);
                too_late = true;
                return;
            }
            HPX_TEST(first == thread_restart_state::signaled);

            suspended_again = true;
            second =
                hpx::this_thread::suspend(thread_schedule_state::suspended);
        });

        wait_for_flag(suspended);
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        hpx::threads::set_thread_state(waiter_id,
            thread_schedule_state::pending, thread_restart_state::signaled);
        signaled = true;

        while (!suspended_again.load() && !too_late.load())
        {
            hpx::this_thread::yield();
        }
        if (too_late.load())
        {
            waiter.get();
            return false;
        }

        // well after the timer's time
        hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
        HPX_TEST(second.load() == thread_restart_state::unknown);

        hpx::threads::set_thread_state(waiter_id,
            thread_schedule_state::pending, thread_restart_state::signaled);
        waiter.get();
        HPX_TEST(second.load() == thread_restart_state::signaled);
        return true;
    }

    ///////////////////////////////////////////////////////////////////////////
    // threads created suspended to run at a given time

    // a future that becomes ready after a time: only its thread waits
    bool test_ready_future_after()
    {
        std::int64_t const before = suspended_threads();

        auto const start = std::chrono::steady_clock::now();
        hpx::future<int> f =
            hpx::make_ready_future_after(std::chrono::milliseconds(200), 42);

        hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
        bool const ready = f.is_ready();
        std::int64_t const suspended = suspended_threads();

        // the future may be ready already
        bool const observed = in_time(start, std::chrono::milliseconds(200));

        HPX_TEST_EQ(f.get(), 42);
        HPX_TEST(std::chrono::steady_clock::now() - start >=
            std::chrono::milliseconds(200));
        if (!observed)
            return false;

        HPX_TEST(!ready);
        HPX_TEST_EQ(suspended, before + 1);
        return true;
    }

    // an interval timer runs its function every interval until it is
    // stopped, and again once it is started again
    void test_interval_timer()
    {
        std::atomic<int> ticks(0);
        hpx::util::interval_timer timer(
            [&ticks] {
                ++ticks;
                return true;
            },
            std::chrono::milliseconds(10), "suspension_timeout");

        // the timer's thread may run rarely on a loaded machine, so wait for
        // its ticks instead of assuming a fixed sleep runs it often enough
        timer.start(false);
        HPX_TEST(wait_for_ticks(timer, ticks, 3));
        HPX_TEST(timer.stop());
        int const stopped = ticks.load();

        // the timeout of the stopped timer's thread doesn't run it
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
        HPX_TEST_EQ(ticks.load(), stopped);

        timer.start(false);
        HPX_TEST(wait_for_ticks(timer, ticks, stopped + 3));
        timer.stop();
        HPX_TEST_LT(stopped + 2, ticks.load());
    }
}    // namespace

int hpx_main()
{
    test_suspension_timeout();
    run_in_time(
        test_suspension_timeout_threads, "test_suspension_timeout_threads");
    run_in_time(test_suspension_timeout_after_notify,
        "test_suspension_timeout_after_notify");
    test_suspension_timeout_after_end();

    test_timer();
    run_in_time(test_timer_threads, "test_timer_threads");
    run_in_time(test_timer_aborted, "test_timer_aborted");

    run_in_time(test_ready_future_after, "test_ready_future_after");
    test_interval_timer();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
