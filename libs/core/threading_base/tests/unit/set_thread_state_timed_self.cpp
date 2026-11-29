//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Shikha Bhadoria
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A timer a thread sets on itself through the public set_thread_state resumes
// the thread when it expires, also if the thread changes its state (here by
// yielding) between setting the timer and suspending.
//
// The timer set through set_thread_state is not tied to a suspension: if it
// is late it resumes whatever suspension of its thread comes next. So each
// scenario runs on an HPX thread of its own, which a late timer can't reach
// once it has finished.

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/threading_base/set_thread_state_timed.hpp>
#include <hpx/threading_base/thread_data.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>

using hpx::threads::thread_restart_state;
using hpx::threads::thread_schedule_state;

namespace {

    hpx::chrono::steady_time_point in_10ms()
    {
        return hpx::chrono::steady_time_point(
            std::chrono::steady_clock::now() + std::chrono::milliseconds(10));
    }

    // the thread suspends right after setting the timer
    void timer_then_suspend()
    {
        hpx::threads::set_thread_state(hpx::threads::get_self_id(), in_10ms());

        thread_restart_state const statex =
            hpx::this_thread::suspend(thread_schedule_state::suspended);
        HPX_TEST(statex == thread_restart_state::timeout);
    }

    // the thread yields between setting the timer and suspending
    void timer_yield_then_suspend()
    {
        auto const deadline = in_10ms();
        hpx::threads::set_thread_state(hpx::threads::get_self_id(), deadline);

        // yield: active -> pending -> active, each change increments the tag
        // of the thread's state
        hpx::this_thread::suspend(thread_schedule_state::pending);

        // A timer that fires while its thread is pending doesn't change the
        // thread's state (it is about to run anyway), so the suspension below
        // would never be resumed. That can only have happened if the
        // deadline has passed by now; then this round is skipped (a timer
        // that fires later finds this thread finished).
        if (std::chrono::steady_clock::now() >= deadline.value())
        {
            return;
        }

        thread_restart_state const statex =
            hpx::this_thread::suspend(thread_schedule_state::suspended);
        HPX_TEST(statex == thread_restart_state::timeout);
    }

    // suspend with a timeout
    void suspend_until()
    {
        thread_restart_state const statex =
            hpx::this_thread::suspend(in_10ms());
        HPX_TEST(statex == thread_restart_state::timeout);
    }

    // Creating the timer thread can yield the caller (elasticity). That
    // advances the tag, so a tag captured before create_thread is stale.
    // set_thread_state_timed must publish the tag after create_thread
    // (#8217). This yield stands in for that scheduling yield.
    void suspend_timeout_with_stale_tag()
    {
        hpx::threads::thread_id_type const id = hpx::threads::get_self_id();
        auto* const data = hpx::threads::get_thread_id_data(id);

        std::int64_t const stale_tag = data->get_state().tag() + 1;

        // yield: active -> pending -> active, each change increments the tag
        hpx::this_thread::suspend(thread_schedule_state::pending);

        std::atomic<bool> timer_started(false);
        hpx::error_code ec;
        (void) hpx::threads::detail::set_thread_state_timed(
            data->get_scheduler_base(), in_10ms(), id,
            thread_schedule_state::pending, thread_restart_state::timeout,
            hpx::threads::thread_priority::boost,
            hpx::threads::thread_schedule_hint(), &timer_started, true,
            stale_tag, ec);
        HPX_TEST(!ec);

        thread_restart_state const statex =
            hpx::this_thread::suspend(thread_schedule_state::suspended);
        HPX_TEST(statex == thread_restart_state::timeout);
    }
}    // namespace

int hpx_main()
{
    // launch::task: each scenario runs on a new HPX thread, never inline
    for (int i = 0; i != 10; ++i)
    {
        hpx::async(hpx::launch::task, &timer_then_suspend).get();
        hpx::async(hpx::launch::task, &timer_yield_then_suspend).get();
        hpx::async(hpx::launch::task, &suspend_until).get();
        hpx::async(hpx::launch::task, &suspend_timeout_with_stale_tag).get();
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
