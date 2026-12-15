//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An HPX thread aborted while it sleeps or waits:
//
// - execution_agent::sleep_for returns thread_restart_state::abort right
//   away, instead of sleeping again until its time is over;
// - hpx::util::yield_while, which suspends the thread after a few rounds,
//   throws yield_aborted, as an aborted yield does.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>

using hpx::threads::thread_restart_state;
using hpx::threads::thread_schedule_state;

namespace {

    void wait_for_flag(std::atomic<bool> const& flag)
    {
        while (!flag.load())
        {
            hpx::this_thread::yield();
        }
    }

    // abort the thread while it is suspended; false if that didn't happen
    // within 10 seconds. The thread may wake up between seeing it
    // suspended and setting its state (a timeout makes it pending): then
    // set_thread_state changes nothing, as the thread is pending already,
    // and has to be tried again.
    bool abort_when_suspended(hpx::threads::thread_id_type const& id)
    {
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (hpx::threads::get_thread_state(id).state() ==
                    thread_schedule_state::suspended &&
                hpx::threads::set_thread_state(id,
                    thread_schedule_state::pending, thread_restart_state::abort)
                        .state() == thread_schedule_state::suspended)
            {
                return true;
            }
            hpx::this_thread::yield();
        }
        return false;
    }

    void test_sleep_for_abort()
    {
        std::atomic<bool> started(false);
        std::atomic<thread_restart_state> result(thread_restart_state::unknown);
        std::chrono::steady_clock::duration slept{};
        hpx::threads::thread_id_type sleeper_id;

        hpx::future<void> sleeper = hpx::async(hpx::launch::task, [&] {
            sleeper_id = hpx::threads::get_self_id();
            started = true;

            auto const start = std::chrono::steady_clock::now();
            result = hpx::execution_base::this_thread::agent().sleep_for(
                std::chrono::seconds(10), hpx::move_only_function<bool()>{},
                "test_sleep_for_abort");
            slept = std::chrono::steady_clock::now() - start;
        });

        wait_for_flag(started);
        HPX_TEST(abort_when_suspended(sleeper_id));
        sleeper.get();

        HPX_TEST(result.load() == thread_restart_state::abort);
        HPX_TEST(slept < std::chrono::seconds(5));
    }

    void test_yield_while_abort()
    {
        std::atomic<bool> started(false);
        std::atomic<bool> aborted(false);
        std::atomic<bool> stop(false);
        hpx::threads::thread_id_type waiter_id;

        hpx::future<void> waiter = hpx::async(hpx::launch::task, [&] {
            waiter_id = hpx::threads::get_self_id();
            started = true;

            // waits until the thread is aborted (or the abort failed)
            try
            {
                hpx::util::yield_while(
                    [&] { return !stop.load(); }, "test_yield_while_abort");
            }
            catch (hpx::exception const& e)
            {
                aborted = e.get_error() == hpx::error::yield_aborted;
            }
        });

        wait_for_flag(started);
        bool const delivered = abort_when_suspended(waiter_id);
        HPX_TEST(delivered);
        if (!delivered)
        {
            stop = true;    // end the wait, so that the test fails, not hangs
        }
        waiter.get();

        HPX_TEST(aborted.load());
    }
}    // namespace

int hpx_main()
{
    test_sleep_for_abort();
    test_yield_while_abort();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
