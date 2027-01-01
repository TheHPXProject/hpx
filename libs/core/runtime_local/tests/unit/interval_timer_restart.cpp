//  Copyright (c) 2026-2027 Pray Karia
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <memory>

void test_restart_from_stopped()
{
    using namespace std::chrono_literals;
    auto const ticks = std::make_shared<std::atomic<int>>(0);
    hpx::util::interval_timer timer(
        [ticks] {
            ticks->fetch_add(1, std::memory_order_relaxed);
            return true;
        },
        1h, "interval_timer_restart_from_stopped");

    HPX_TEST(timer.start(false));
    HPX_TEST(!timer.is_terminated());
    HPX_TEST(timer.stop());
    HPX_TEST(!timer.is_terminated());
    HPX_TEST(timer.restart(true));
    HPX_TEST_EQ(ticks->load(std::memory_order_relaxed), 1);
    HPX_TEST(timer.stop(true));
    HPX_TEST(timer.is_terminated());
    HPX_TEST(!timer.start(false));
    HPX_TEST(!timer.restart(true));
}

// A timer that is started again while its function runs calls the function once
// more, also if the function returns false (don't repeat): start() has returned
// true, so its caller relies on that call.
void test_start_while_evaluating()
{
    using namespace std::chrono_literals;

    struct state
    {
        std::atomic<int> ticks{0};
        std::atomic<bool> evaluating{false};
        std::atomic<bool> started_again{false};
    };
    auto const s = std::make_shared<state>();

    hpx::util::interval_timer timer(
        [s] {
            if (s->ticks.fetch_add(1, std::memory_order_relaxed) == 0)
            {
                // the first call goes on until the timer was started again
                s->evaluating.store(true, std::memory_order_release);
                hpx::util::yield_while([&] {
                    return !s->started_again.load(std::memory_order_acquire);
                });
            }
            return false;
        },
        100ms, "interval_timer_start_while_evaluating");

    HPX_TEST(timer.start(false));
    hpx::util::yield_while(
        [&] { return !s->evaluating.load(std::memory_order_acquire); });

    // the interval is long enough for the first call to end before the second
    // one begins, otherwise the test wouldn't show the error
    HPX_TEST(timer.start(false));
    s->started_again.store(true, std::memory_order_release);

    auto const deadline = std::chrono::steady_clock::now() + 10s;
    while (s->ticks.load(std::memory_order_relaxed) < 2 &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(1ms);
    }
    HPX_TEST_EQ(s->ticks.load(std::memory_order_relaxed), 2);

    // nobody has started it during the second call: that has ended the timer
    while (
        !timer.is_terminated() && std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(1ms);
    }
    HPX_TEST(timer.is_terminated());
    HPX_TEST(!timer.start(false));
}

int hpx_main()
{
    test_restart_from_stopped();
    test_start_while_evaluating();
    using namespace std::chrono_literals;
    auto const ticks = std::make_shared<std::atomic<int>>(0);
    hpx::util::interval_timer timer(
        [ticks] {
            ticks->fetch_add(1, std::memory_order_relaxed);
            return true;
        },
        1ms, "interval_timer_restart");

    HPX_TEST(timer.restart(false));

    // Exercise restart while the timer thread can expire and change state.
    for (int i = 0; i != 100; ++i)
    {
        hpx::this_thread::sleep_for(1ms);
        timer.restart(false);
    }

    int const expected = ticks->load(std::memory_order_relaxed) + 2;
    auto const deadline = std::chrono::steady_clock::now() + 10s;
    while (ticks->load(std::memory_order_relaxed) < expected &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(1ms);
    }
    HPX_TEST_LTE(expected, ticks->load(std::memory_order_relaxed));

    timer.stop(true);
    HPX_TEST(!timer.restart(false));

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
