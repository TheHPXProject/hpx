//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The spinlock deadlock detection is for the waits of locks only: with a
// small limit, the runtime still starts and stops, and the waits for an event
// (yield_while(predicate, name), yield_while_count) wait as long as they need
// to, while a wait of a lock that takes more rounds than the limit throws,
// also one that suspends (yield_while_lock).

#include <hpx/config.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <string>
#include <thread>
#include <vector>

namespace {

    // a flag set by an OS thread after a while, far more rounds of a wait
    // than the limit of 100
    struct delayed_flag
    {
        delayed_flag()
          : thread([this] {
              std::this_thread::sleep_for(std::chrono::milliseconds(50));
              done.store(true);
          })
        {
        }

        delayed_flag(delayed_flag const&) = delete;
        delayed_flag& operator=(delayed_flag const&) = delete;

        ~delayed_flag()
        {
            thread.join();
        }

        std::atomic<bool> done{false};
        std::thread thread;
    };

    void test_event_wait()
    {
        delayed_flag flag;
        bool threw = false;
        try
        {
            hpx::util::yield_while(
                [&] { return !flag.done.load(); }, "test_event_wait");
        }
        catch (...)
        {
            threw = true;
        }
        HPX_TEST(!threw);
        HPX_TEST(flag.done.load());
    }

    void test_counted_event_wait()
    {
        delayed_flag flag;
        bool threw = false;
        try
        {
            hpx::util::detail::yield_while_count(
                [&] { return !flag.done.load(); }, 2,
                "test_counted_event_wait");
        }
        catch (...)
        {
            threw = true;
        }
        HPX_TEST(!threw);
        HPX_TEST(flag.done.load());
    }

    void test_lock_wait()
    {
#if defined(HPX_HAVE_SPINLOCK_DEADLOCK_DETECTION)
        HPX_TEST(hpx::util::detail::get_spinlock_break_on_deadlock_enabled());
        HPX_TEST_EQ(hpx::util::detail::get_spinlock_deadlock_detection_limit(),
            std::size_t(100));

        // a wait of a lock that would take 1000 rounds throws after 100
        std::size_t rounds = 0;
        bool deadlock = false;
        try
        {
            hpx::util::yield_while<true>(
                [&] { return ++rounds < 1000; }, "test_lock_wait");
        }
        catch (hpx::exception const& e)
        {
            deadlock = e.get_error() == hpx::error::deadlock;
        }
        HPX_TEST(deadlock);
        HPX_TEST(rounds < 1000);

        // as does one that suspends after a few rounds of yielding
        rounds = 0;
        deadlock = false;
        try
        {
            hpx::util::yield_while_lock(
                [&] { return ++rounds < 1000; }, "test_suspending_lock_wait");
        }
        catch (hpx::exception const& e)
        {
            deadlock = e.get_error() == hpx::error::deadlock;
        }
        HPX_TEST(deadlock);
        HPX_TEST(rounds < 1000);
#endif
    }
}    // namespace

int hpx_main()
{
    test_event_wait();
    test_counted_event_wait();
    test_lock_wait();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init_params init_args;
#if defined(HPX_HAVE_SPINLOCK_DEADLOCK_DETECTION)
    // the settings exist only with the detection compiled in
    init_args.cfg = {"hpx.spinlock_deadlock_detection=1",
        "hpx.spinlock_deadlock_detection_limit=100"};
#endif

    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv, init_args), 0);
    return hpx::util::report_errors();
}
