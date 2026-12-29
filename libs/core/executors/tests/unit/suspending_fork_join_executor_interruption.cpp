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
#include <thread>
#include <vector>

namespace {

    void test_interrupted_region()
    {
        using hpx::execution::experimental::suspending_fork_join_executor;

        if (hpx::get_num_worker_threads() < 2)
        {
            return;
        }

        suspending_fork_join_executor exec(
            hpx::threads::thread_priority::normal,
            hpx::threads::thread_stacksize::small_,
            suspending_fork_join_executor::loop_schedule::static_,
            std::chrono::nanoseconds(0));
        std::atomic<bool> caller_ran{false};
        std::atomic<bool> release_workers{false};
        std::atomic<std::size_t> completed{0};
        std::size_t completed_when_caller_left = 0;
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
            completed_when_caller_left =
                completed.load(std::memory_order_acquire);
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
        HPX_TEST_EQ(completed_when_caller_left, shape.size());
    }

    void test_busy_region()
    {
        using hpx::execution::experimental::suspending_fork_join_executor;

        if (hpx::get_num_worker_threads() < 2)
        {
            return;
        }

        // Match the issue's busy body and default spin duration. The body has
        // no HPX interruption point; a separate OS thread releases it so an
        // HPX worker cannot starve the controller while all workers are busy.
        suspending_fork_join_executor const exec;
        std::vector<int> const shape(hpx::get_num_worker_threads());
        for (int round = 0; round != 12; ++round)
        {
            std::atomic<bool> worker_entered{false};
            std::atomic<bool> caller_share_completed{false};
            std::atomic<bool> release{false};
            std::atomic<std::size_t> completed{0};
            std::size_t completed_when_caller_left = 0;
            bool interrupted = false;
            bool caller_suspended = false;
            std::exception_ptr unexpected;

            hpx::thread caller([&] {
                hpx::thread::id const self = hpx::this_thread::get_id();
                try
                {
                    hpx::parallel::execution::bulk_sync_execute(
                        exec,
                        [&](int) {
                            if (hpx::this_thread::get_id() != self)
                            {
                                worker_entered.store(
                                    true, std::memory_order_release);
                                while (!release.load(std::memory_order_acquire))
                                {
                                }
                            }
                            else
                            {
                                while (!worker_entered.load(
                                           std::memory_order_acquire) &&
                                    !release.load(std::memory_order_acquire))
                                {
                                    hpx::this_thread::yield();
                                }
                            }
                            completed.fetch_add(1, std::memory_order_relaxed);
                            if (hpx::this_thread::get_id() == self)
                            {
                                caller_share_completed.store(
                                    true, std::memory_order_release);
                            }
                        },
                        shape);
                }
                catch (hpx::thread_interrupted const&)
                {
                    interrupted = true;
                }
                catch (...)
                {
                    unexpected = std::current_exception();
                }
                completed_when_caller_left =
                    completed.load(std::memory_order_acquire);
            });
            hpx::thread::id const caller_id = caller.get_id();
            hpx::thread::native_handle_type const caller_handle =
                caller.native_handle();

            std::thread controller([&] {
                for (int attempts = 0; attempts != 2000 &&
                    (!worker_entered.load(std::memory_order_acquire) ||
                        !caller_share_completed.load(
                            std::memory_order_acquire));
                    ++attempts)
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
                if (worker_entered.load(std::memory_order_acquire) &&
                    caller_share_completed.load(std::memory_order_acquire))
                {
                    for (int attempts = 0;
                        attempts != 2000 && !caller_suspended; ++attempts)
                    {
                        caller_suspended =
                            hpx::threads::get_thread_state(caller_handle)
                                .state() ==
                            hpx::threads::thread_schedule_state::suspended;
                        if (!caller_suspended)
                        {
                            std::this_thread::sleep_for(
                                std::chrono::milliseconds(1));
                        }
                    }
                }
                if (caller_suspended)
                {
                    hpx::thread::interrupt(caller_id);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                release.store(true, std::memory_order_release);
            });

            caller.join();
            controller.join();
            HPX_TEST(worker_entered.load(std::memory_order_acquire));
            HPX_TEST(caller_share_completed.load(std::memory_order_acquire));
            HPX_TEST(caller_suspended);
            HPX_TEST(!unexpected);
            HPX_TEST(interrupted);
            HPX_TEST_EQ(completed_when_caller_left, shape.size());
        }
    }
}    // namespace

int hpx_main()
{
    test_interrupted_region();
    test_busy_region();
    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
