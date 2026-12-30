//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A thread that was notified takes the lock again before it returns from its
// wait. If the lock is held by another thread, it yields or suspends meanwhile,
// and may be interrupted there. The interruption has to wait until the lock was
// taken: the thread reports it at its next interruption point.

#include <hpx/condition_variable.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/lock_registration.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/mutex.hpp>
#include <hpx/shared_mutex.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <mutex>

// wait(lock, waiting) waits until notify(lock) was called, which keeps the lock
template <typename Mutex, typename Wait, typename Notify>
void test_interrupted_relock(Wait const& wait, Notify const& notify)
{
    for (int i = 0; i != 100; ++i)
    {
        Mutex mtx;
        bool waiting = false;
        std::atomic<bool> owned = false;
        std::atomic<bool> interrupted = false;

        hpx::thread t([&] {
            std::unique_lock<Mutex> l(mtx);
            waiting = true;
            try
            {
                wait(l, waiting);
            }
            catch (hpx::thread_interrupted const&)
            {
                interrupted = true;
            }
            owned = l.owns_lock();
            l.unlock();    // must not throw either

            try
            {
                // a request that arrived meanwhile is still pending
                hpx::this_thread::interruption_point();
            }
            catch (hpx::thread_interrupted const&)
            {
                interrupted = true;
            }
        });

        while (true)
        {
            std::unique_lock<Mutex> l(mtx);
            if (waiting)
            {
                // the notified thread can't leave its wait before l is released
                // (notifying it may yield, which is fine with this lock held)
                [[maybe_unused]] hpx::util::ignore_all_while_checking const
                    ignore_lock;

                waiting = false;
                notify(l);
                hpx::chrono::high_resolution_timer const timer;
                while (timer.elapsed_microseconds() < 200)
                {
                }
                t.interrupt();
                break;
            }
            l.unlock();
            hpx::this_thread::yield();
        }

        t.join();
        HPX_TEST(owned);
        HPX_TEST(interrupted);
    }
}

// Interrupt a thread that was notified, and one that is still waiting.
template <typename Mutex, typename Wait, typename Notify>
void test_interrupted(Wait const& wait, Notify const& notify)
{
    test_interrupted_relock<Mutex>(wait, notify);
    test_interrupted_relock<Mutex>(wait, [](auto&) {});
}

int hpx_main()
{
    auto const wait = [](auto& cv) {
        return [&cv](auto& l, bool&) { cv.wait(l); };
    };
    auto const wait_for = [](auto& cv) {
        return [&cv](auto& l, bool&) { cv.wait_for(l, std::chrono::hours(1)); };
    };
    auto const wait_for_predicate = [](auto& cv) {
        return [&cv](auto& l, bool& waiting) {
            cv.wait_for(l, std::chrono::hours(1), [&] { return !waiting; });
        };
    };
    auto const notify = [](auto& cv) {
        return [&cv](auto&) { cv.notify_one(); };
    };

    {
        hpx::lcos::local::detail::condition_variable cv;
        auto const notify_locked = [&](auto& l) { cv.notify_one_no_unlock(l); };
        test_interrupted<hpx::spinlock>(wait(cv), notify_locked);
        test_interrupted<hpx::spinlock>(wait_for(cv), notify_locked);
    }
    {
        hpx::condition_variable cv;
        test_interrupted<hpx::mutex>(wait(cv), notify(cv));
        test_interrupted<hpx::mutex>(wait_for(cv), notify(cv));
        test_interrupted<hpx::mutex>(wait_for_predicate(cv), notify(cv));
    }
    {
        hpx::condition_variable_any cv;
        test_interrupted<hpx::spinlock>(wait(cv), notify(cv));
        test_interrupted<hpx::spinlock>(wait_for(cv), notify(cv));
        test_interrupted<hpx::spinlock>(wait_for_predicate(cv), notify(cv));
        test_interrupted<hpx::shared_mutex>(wait(cv), notify(cv));
    }
    {
        // the guards themselves (yield() is noexcept, it can't report an
        // interruption)
        std::atomic<bool> notified = false;
        auto const notify_flag = [&](auto&) { notified = true; };
        auto const wait_unlocked = [&](auto& l, bool&) {
            notified = false;
            hpx::unlock_guard ul(l);
            while (!notified)
            {
                hpx::this_thread::suspend();
            }
        };
        auto const wait_relocked = [&](auto& l, bool&) {
            notified = false;
            hpx::unlock_guard ul(l);
            while (!notified)
            {
                hpx::this_thread::suspend();
            }
            hpx::relock_guard const rl(ul);
        };
        test_interrupted<hpx::mutex>(wait_unlocked, notify_flag);
        test_interrupted<hpx::mutex>(wait_relocked, notify_flag);
        test_interrupted<hpx::spinlock>(wait_unlocked, notify_flag);
        test_interrupted<hpx::spinlock>(wait_relocked, notify_flag);
    }
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
