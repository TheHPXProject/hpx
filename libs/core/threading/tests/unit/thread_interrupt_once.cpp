//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A thread that is running when it is interrupted, and notices that at an
// interruption point, must not be disturbed afterwards: its later suspensions
// have nothing to do with the interruption.

#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>

void test_running_thread()
{
    std::atomic<bool> running(false);
    std::atomic<int> interruptions(0);
    std::atomic<bool> disturbed(false);

    hpx::thread t([&] {
        running = true;
        try
        {
            // runs most of the time, but lets the other thread in if that one
            // waits for the same core (yield() is noexcept, this may notice the
            // interruption already)
            for (int i = 1; !hpx::this_thread::interruption_requested(); ++i)
            {
                if (i % 10000 == 0)
                {
                    hpx::this_thread::suspend(
                        hpx::threads::thread_schedule_state::pending);
                }
            }
            hpx::this_thread::interruption_point();
        }
        catch (hpx::thread_interrupted const&)
        {
            ++interruptions;
        }

        try
        {
            for (int i = 0; i != 10; ++i)
            {
                hpx::this_thread::sleep_for(std::chrono::microseconds(50));
            }
        }
        catch (...)
        {
            disturbed = true;
        }
    });

    while (!running)
    {
        hpx::this_thread::yield();
    }
    t.interrupt();
    t.join();

    HPX_TEST_EQ(interruptions.load(), 1);
    HPX_TEST(!disturbed);
}

// A thread that is about to suspend itself is woken.
void test_suspending_thread(std::chrono::nanoseconds const busy)
{
    std::atomic<bool> running(false);
    std::atomic<bool> interrupted(false);

    hpx::thread t([&] {
        try
        {
            running = true;
            auto const end = std::chrono::steady_clock::now() + busy;
            while (std::chrono::steady_clock::now() < end)
            {
            }
            hpx::this_thread::sleep_for(std::chrono::hours(1));
        }
        catch (hpx::thread_interrupted const&)
        {
            interrupted = true;
        }
    });

    while (!running)
    {
        hpx::this_thread::yield();
    }
    t.interrupt();
    t.join();

    HPX_TEST(interrupted);
}

int hpx_main()
{
    for (int i = 0; i != 500; ++i)
    {
        test_running_thread();
        test_suspending_thread(std::chrono::nanoseconds(i % 50 * 40));
    }
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
