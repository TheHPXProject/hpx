//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <exception>
#include <vector>

namespace {

    void test_interrupted_region()
    {
        using hpx::execution::experimental::suspending_fork_join_executor;

        suspending_fork_join_executor exec(
            hpx::threads::thread_priority::normal,
            hpx::threads::thread_stacksize::small_,
            suspending_fork_join_executor::loop_schedule::static_,
            std::chrono::nanoseconds(0));
        std::atomic<bool> caller_ran{false};
        std::atomic<bool> release_workers{false};
        std::atomic<std::size_t> completed{0};
        std::atomic<bool> interrupted{false};
        std::exception_ptr unexpected;

        std::vector<int> const shape(64);
        hpx::thread caller([&] {
            hpx::thread::id const caller_id = hpx::this_thread::get_id();
            try
            {
                hpx::parallel::execution::bulk_sync_execute(
                    exec,
                    [&](int) {
                        if (hpx::this_thread::get_id() == caller_id)
                        {
                            caller_ran.store(true, std::memory_order_release);
                        }
                        else
                        {
                            // Hold the worker shares while the caller enters
                            // its wait, but let the controlling thread run.
                            while (!release_workers.load(
                                std::memory_order_acquire))
                            {
                                hpx::this_thread::yield();
                            }
                        }
                        completed.fetch_add(1, std::memory_order_relaxed);
                    },
                    shape);
            }
            catch (hpx::thread_interrupted const&)
            {
                interrupted.store(true, std::memory_order_release);
            }
            catch (...)
            {
                unexpected = std::current_exception();
            }
        });

        while (!caller_ran.load(std::memory_order_acquire))
        {
            hpx::this_thread::yield();
        }
        bool caller_suspended = false;
        for (int attempts = 0; attempts != 1000 && !caller_suspended;
            ++attempts)
        {
            caller_suspended =
                hpx::threads::get_thread_state(caller.native_handle())
                    .state() == hpx::threads::thread_schedule_state::suspended;
            if (!caller_suspended)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        HPX_TEST(caller_suspended);
        if (caller_suspended)
        {
            caller.interrupt();
        }
        release_workers.store(true, std::memory_order_release);
        caller.join();

        HPX_TEST(!unexpected);
        HPX_TEST(interrupted.load(std::memory_order_acquire));
        HPX_TEST_EQ(completed.load(std::memory_order_acquire), shape.size());
    }
}    // namespace

int hpx_main()
{
    test_interrupted_region();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
