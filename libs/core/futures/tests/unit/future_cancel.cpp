//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/type_support.hpp>

#include <atomic>
#include <chrono>
#include <exception>

namespace {

    template <typename Future>
    void expect_error(Future& f, hpx::error expected)
    {
        bool caught = false;
        try
        {
            f.get();
        }
        catch (hpx::exception const& e)
        {
            caught = (e.get_error() == expected);
        }
        HPX_TEST(caught);
    }

    // When canceling a running task/continuation, either cancel() stores
    // future_cancelled or the interrupted worker unwinds first and stores
    // hpx::thread_interrupted.
    template <typename Future>
    void expect_cancelled(Future& f)
    {
        bool caught = false;
        try
        {
            f.get();
        }
        catch (hpx::thread_interrupted const&)
        {
            caught = true;
        }
        catch (hpx::exception const& e)
        {
            caught = (e.get_error() == hpx::error::future_cancelled);
        }
        HPX_TEST(caught);
    }

    // 1. Canceling an unstarted continuation must not self-deadlock on mtx_,
    //    and completing the predecessor afterward must not terminate via
    //    task_already_started inside run_on_completed().
    void test_cancel_unstarted_continuation()
    {
        hpx::promise<int> p;
        hpx::future<int> f1 = p.get_future();

        std::atomic<bool> cont_ran{false};
        hpx::future<int> f2 = f1.then([&cont_ran](hpx::future<int> f) {
            cont_ran.store(true, std::memory_order_relaxed);
            return f.get() + 1;
        });

        auto state = hpx::traits::detail::get_shared_state(f2);
        HPX_TEST(state->cancelable());
        state->cancel();

        HPX_TEST(f2.is_ready());
        HPX_TEST(f2.has_exception());
        expect_error(f2, hpx::error::future_cancelled);

        // Fulfilling the predecessor must not invoke the canceled continuation
        // or throw task_already_started into run_on_completed().
        p.set_value(41);
        HPX_TEST(!cont_ran.load(std::memory_order_relaxed));
    }

    // 2. Canceling an unstarted cancelable_task_base (futures_factory with
    //    Cancelable=true) must complete the future with future_cancelled
    //    without throwing thread_interrupted into the caller.
    void test_cancel_unstarted_task()
    {
        std::atomic<bool> task_ran{false};
        hpx::lcos::local::futures_factory<int(), true> factory([&task_ran]() {
            task_ran.store(true, std::memory_order_relaxed);
            return 42;
        });

        hpx::future<int> f = factory.get_future();
        auto state = hpx::traits::detail::get_shared_state(f);
        HPX_TEST(state->cancelable());

        state->cancel();

        HPX_TEST(f.is_ready());
        HPX_TEST(f.has_exception());
        expect_error(f, hpx::error::future_cancelled);
        HPX_TEST(!task_ran.load(std::memory_order_relaxed));
    }

    // 3. When a cancelable task has been started (started_ == true) via
    //    factory() on the current thread (no reset_id), cancel() must throw
    //    future_can_not_be_cancelled WITHOUT poisoning the shared state.
    void test_cancel_not_cancellable_does_not_poison_future()
    {
        hpx::lcos::local::latch entered(1);
        hpx::lcos::local::latch release(1);

        hpx::lcos::local::futures_factory<int(), true> factory([&]() {
            entered.count_down(1);
            release.wait();
            return 99;
        });

        hpx::future<int> f = factory.get_future();
        auto state = hpx::traits::detail::get_shared_state(f);

        // Run synchronously on a helper thread via factory() (do_run directly,
        // without run_impl's reset_id, so id_ == invalid_thread_id).
        hpx::future<void> runner = hpx::async([&factory]() { factory(); });
        entered.wait();

        bool threw_cannot_cancel = false;
        try
        {
            state->cancel();
        }
        catch (hpx::exception const& e)
        {
            threw_cannot_cancel =
                (e.get_error() == hpx::error::future_can_not_be_cancelled);
        }
        HPX_TEST(threw_cannot_cancel);

        // The future must NOT have been poisoned by future_can_not_be_cancelled.
        HPX_TEST(!f.is_ready());

        release.count_down(1);
        runner.get();

        HPX_TEST(f.is_ready());
        HPX_TEST(f.has_value());
        HPX_TEST_EQ(f.get(), 99);
    }

    // 4. Canceling a running async continuation must interrupt the worker and
    //    complete the future with cancellation without terminating on
    //    promise_already_satisfied when the worker unwinds.
    void test_cancel_running_continuation()
    {
        hpx::lcos::local::latch entered(1);
        hpx::lcos::local::latch exited(1);
        hpx::promise<void> p;
        hpx::future<void> f1 = p.get_future();

        hpx::future<int> f2 =
            f1.then(hpx::launch::async, [&](hpx::future<void>) {
                auto on_exit = hpx::experimental::scope_exit(
                    [&exited]() noexcept { exited.count_down(1); });
                entered.count_down(1);
                for (int i = 0; i != 1000; ++i)
                {
                    hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                return 7;
            });

        p.set_value();
        entered.wait();

        auto state = hpx::traits::detail::get_shared_state(f2);
        state->cancel();

        HPX_TEST(f2.is_ready());
        HPX_TEST(f2.has_exception());
        expect_cancelled(f2);

        exited.wait();
    }

    // 5. Canceling a running cancelable_task_base posted via futures_factory
    //    must interrupt the worker and not terminate when noexcept do_run()
    //    catches thread_interrupted.
    void test_cancel_running_task()
    {
        hpx::lcos::local::latch entered(1);
        hpx::lcos::local::latch exited(1);
        hpx::lcos::local::futures_factory<int(), true> factory([&]() {
            auto on_exit = hpx::experimental::scope_exit(
                [&exited]() noexcept { exited.count_down(1); });
            entered.count_down(1);
            for (int i = 0; i != 1000; ++i)
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return 7;
        });

        hpx::future<int> f = factory.get_future();
        factory.post();
        entered.wait();

        auto state = hpx::traits::detail::get_shared_state(f);
        state->cancel();

        HPX_TEST(f.is_ready());
        HPX_TEST(f.has_exception());
        expect_cancelled(f);

        exited.wait();
    }

    // 6. Canceling an already-ready future/continuation is a no-op.
    void test_cancel_already_ready()
    {
        hpx::promise<int> p;
        hpx::future<int> f1 = p.get_future();
        hpx::future<int> f2 =
            f1.then([](hpx::future<int> f) { return f.get() + 1; });

        p.set_value(41);
        f2.wait();
        HPX_TEST(f2.is_ready());

        auto state = hpx::traits::detail::get_shared_state(f2);
        state->cancel();

        HPX_TEST(f2.has_value());
        HPX_TEST_EQ(f2.get(), 42);
    }

    // 7. Canceling a running synchronous continuation must not publish or
    //    interrupt the predecessor-completing caller thread.
    void test_cancel_running_sync_continuation_does_not_interrupt_caller()
    {
        hpx::lcos::local::latch entered(1);
        hpx::lcos::local::latch release(1);
        hpx::promise<int> p;
        hpx::future<int> f1 = p.get_future();

        hpx::future<int> f2 =
            f1.then(hpx::launch::sync, [&](hpx::future<int> f) {
                entered.count_down(1);
                release.wait();
                return f.get() + 1;
            });

        hpx::future<void> caller = hpx::async([&]() {
            p.set_value(41);
            // Must not throw hpx::thread_interrupted on subsequent caller work.
            hpx::this_thread::interruption_point();
        });

        entered.wait();

        auto state = hpx::traits::detail::get_shared_state(f2);
        bool threw_cannot_cancel = false;
        try
        {
            state->cancel();
        }
        catch (hpx::exception const& e)
        {
            threw_cannot_cancel =
                (e.get_error() == hpx::error::future_can_not_be_cancelled);
        }
        HPX_TEST(threw_cannot_cancel);
        HPX_TEST(!f2.is_ready());

        release.count_down(1);
        caller.get();

        HPX_TEST(f2.is_ready());
        HPX_TEST(f2.has_value());
        HPX_TEST_EQ(f2.get(), 42);
    }
}    // namespace

int hpx_main()
{
    test_cancel_unstarted_continuation();
    test_cancel_unstarted_task();
    test_cancel_not_cancellable_does_not_poison_future();
    test_cancel_running_continuation();
    test_cancel_running_task();
    test_cancel_already_ready();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");
    return hpx::util::report_errors();
}
