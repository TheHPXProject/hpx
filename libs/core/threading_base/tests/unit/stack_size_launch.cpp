//  Copyright (c) 2026 K S Nithurshen
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks that the stack size of a function reaches the thread it runs in.
// hpx::post, with the async and the fork policy, gives the thread the stack
// size of the function, no stack included, over the one of the executor; a
// function without one keeps the executor's. run_as_hpx_thread and
// hpx::thread give the thread the stack size of the function as well, over
// the one of the policy, but a function that needs no stack doesn't make their
// threads stackless: they run code of their own after the function, which may
// suspend. hpx::async does the same, as setting the future's value can run
// continuations, but an executor that says nostack still makes its thread
// stackless.

#include <hpx/execution.hpp>
#include <hpx/functional.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <cstddef>
#include <thread>
#include <utility>

using hpx::threads::thread_stacksize;

namespace {

    // the stack size of the running thread, no_stack_marker if it has none
    constexpr std::ptrdiff_t no_stack_marker = -2;

    std::ptrdiff_t stack_size_here()
    {
        if (hpx::threads::get_self_id_data()->is_stackless())
        {
            return no_stack_marker;
        }
        return hpx::threads::get_stack_size(hpx::threads::get_self_id());
    }

    std::ptrdiff_t expected(thread_stacksize const stack_size)
    {
        if (stack_size == thread_stacksize::nostack)
        {
            return no_stack_marker;
        }
        return hpx::threads::get_stack_size(stack_size);
    }

    // Launches a function that records the stack size of its thread, wrapped
    // by wrap, and returns that stack size. The function must not suspend, as
    // it may run without a stack: it stores the stack size in an atomic that
    // the caller polls, instead of signalling the caller.
    template <typename Wrap, typename Launch>
    std::ptrdiff_t posted_stack_size(Wrap wrap, Launch launch)
    {
        std::atomic<std::ptrdiff_t> result(-1);
        launch(wrap([&result] { result.store(stack_size_here()); }));
        while (result.load() == -1)
        {
            hpx::this_thread::yield();
        }
        return result.load();
    }

    auto const plain = [](auto f) { return f; };
    auto const no_stack = [](auto f) { return hpx::no_stack(std::move(f)); };
    auto const large_stack = [](auto f) {
        return hpx::large_stack(std::move(f));
    };
    auto const huge_stack = [](auto f) {
        return hpx::huge_stack(std::move(f));
    };

    // Runs run on a thread that isn't an HPX thread and waits for it. The
    // HPX thread that run_as_hpx_thread creates there needs a worker thread,
    // so waiting must not block the one this HPX thread runs on: it yields
    // until run is done, and joins only then.
    template <typename Run>
    void on_other_thread(Run run)
    {
        std::atomic<bool> done(false);
        std::thread t([&] {
            run();
            done.store(true);
        });
        while (!done.load())
        {
            hpx::this_thread::yield();
        }
        t.join();
    }

    // runs f on a new HPX thread from a thread that isn't one, and waits
    template <typename F>
    std::ptrdiff_t run_as_hpx_thread_stack_size(F f)
    {
        std::ptrdiff_t result = -1;
        on_other_thread([&] { result = hpx::run_as_hpx_thread(std::move(f)); });
        return result;
    }

    template <typename F>
    std::ptrdiff_t run_as_hpx_thread_stack_size(hpx::launch policy, F f)
    {
        std::ptrdiff_t result = -1;
        on_other_thread(
            [&] { result = hpx::run_as_hpx_thread(policy, std::move(f)); });
        return result;
    }

    template <typename F>
    std::ptrdiff_t thread_stack_size(F f)
    {
        std::ptrdiff_t result = -1;
        hpx::thread t(std::move(f), &result);
        t.join();
        return result;
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
void test_post()
{
    // the stack sizes differ, so the checks below tell them apart
    HPX_TEST_NEQ(
        expected(thread_stacksize::large), expected(thread_stacksize::small_));
    HPX_TEST_NEQ(
        expected(thread_stacksize::huge), expected(thread_stacksize::small_));

    auto const post = [](auto f) { hpx::post(std::move(f)); };
    HPX_TEST_EQ(posted_stack_size(large_stack, post),
        expected(thread_stacksize::large));
    HPX_TEST_EQ(
        posted_stack_size(no_stack, post), expected(thread_stacksize::nostack));
    HPX_TEST_EQ(
        posted_stack_size(plain, post), expected(thread_stacksize::default_));

    // the stack size of the function wins over the one of the executor
    hpx::execution::parallel_executor small_exec(thread_stacksize::small_);
    auto const post_small = [&](auto f) {
        hpx::post(small_exec, std::move(f));
    };
    HPX_TEST_EQ(posted_stack_size(huge_stack, post_small),
        expected(thread_stacksize::huge));
    HPX_TEST_EQ(posted_stack_size(no_stack, post_small),
        expected(thread_stacksize::nostack));

    // a function without one keeps the one of the executor
    hpx::execution::parallel_executor large_exec(thread_stacksize::large);
    auto const post_large = [&](auto f) {
        hpx::post(large_exec, std::move(f));
    };
    HPX_TEST_EQ(posted_stack_size(plain, post_large),
        expected(thread_stacksize::large));

    // the fork policy runs the function in a new thread as well
    hpx::execution::parallel_executor fork_exec(hpx::launch::fork);
    auto const post_fork = [&](auto f) { hpx::post(fork_exec, std::move(f)); };
    HPX_TEST_EQ(posted_stack_size(large_stack, post_fork),
        expected(thread_stacksize::large));
    HPX_TEST_EQ(posted_stack_size(no_stack, post_fork),
        expected(thread_stacksize::nostack));
}

///////////////////////////////////////////////////////////////////////////////
void test_run_as_hpx_thread()
{
    HPX_TEST_EQ(
        run_as_hpx_thread_stack_size(hpx::large_stack(&stack_size_here)),
        expected(thread_stacksize::large));
    HPX_TEST_EQ(run_as_hpx_thread_stack_size(&stack_size_here),
        expected(thread_stacksize::default_));

    // the thread signals the waiting thread after the function, so a
    // function that needs no stack runs on a stack all the same
    HPX_TEST_EQ(run_as_hpx_thread_stack_size(hpx::no_stack(&stack_size_here)),
        expected(thread_stacksize::default_));

    // the stack size of the function wins over the one of the policy
    hpx::launch policy = hpx::launch::async;
    policy.set_stacksize(thread_stacksize::small_);
    HPX_TEST_EQ(
        run_as_hpx_thread_stack_size(policy, hpx::huge_stack(&stack_size_here)),
        expected(thread_stacksize::huge));
    HPX_TEST_EQ(run_as_hpx_thread_stack_size(policy, &stack_size_here),
        expected(thread_stacksize::small_));

    // the thread needs a stack, also if the policy says nostack
    hpx::launch nostack_policy = hpx::launch::async;
    nostack_policy.set_stacksize(thread_stacksize::nostack);
    HPX_TEST_EQ(run_as_hpx_thread_stack_size(nostack_policy, &stack_size_here),
        expected(thread_stacksize::default_));
    HPX_TEST_EQ(run_as_hpx_thread_stack_size(
                    nostack_policy, hpx::no_stack(&stack_size_here)),
        expected(thread_stacksize::default_));
    HPX_TEST_EQ(run_as_hpx_thread_stack_size(
                    nostack_policy, hpx::large_stack(&stack_size_here)),
        expected(thread_stacksize::large));

    // and the overload for functions without a result
    std::ptrdiff_t result = -1;
    on_other_thread([&] {
        hpx::run_as_hpx_thread(
            hpx::large_stack([&result] { result = stack_size_here(); }));
    });
    HPX_TEST_EQ(result, expected(thread_stacksize::large));
}

///////////////////////////////////////////////////////////////////////////////
void test_thread()
{
    auto const record = [](std::ptrdiff_t* result) {
        *result = stack_size_here();
    };

    HPX_TEST_EQ(thread_stack_size(hpx::large_stack(record)),
        expected(thread_stacksize::large));
    HPX_TEST_EQ(
        thread_stack_size(record), expected(thread_stacksize::default_));

    // the thread runs the thread exit callbacks after the function, so a
    // function that needs no stack runs on a stack all the same
    HPX_TEST_EQ(thread_stack_size(hpx::no_stack(record)),
        expected(thread_stacksize::default_));
}

///////////////////////////////////////////////////////////////////////////////
void test_async()
{
    HPX_TEST_EQ(hpx::async(hpx::large_stack(&stack_size_here)).get(),
        expected(thread_stacksize::large));
    HPX_TEST_EQ(hpx::async(&stack_size_here).get(),
        expected(thread_stacksize::default_));

    // setting the future's value can run continuations that may suspend, so
    // a function that needs no stack runs on a stack all the same
    HPX_TEST_EQ(hpx::async(hpx::no_stack(&stack_size_here)).get(),
        expected(thread_stacksize::default_));

    // the stack size of the function wins over the one of the executor
    hpx::execution::parallel_executor small_exec(thread_stacksize::small_);
    HPX_TEST_EQ(hpx::async(small_exec, hpx::huge_stack(&stack_size_here)).get(),
        expected(thread_stacksize::huge));
    HPX_TEST_EQ(hpx::async(small_exec, &stack_size_here).get(),
        expected(thread_stacksize::small_));

    // an executor that says nostack still makes the thread stackless, for
    // functions with and without a stack size of their own, but not over a
    // stack size the function needs
    hpx::execution::parallel_executor nostack_exec(thread_stacksize::nostack);
    HPX_TEST_EQ(hpx::async(nostack_exec, &stack_size_here).get(),
        expected(thread_stacksize::nostack));
    HPX_TEST_EQ(hpx::async(nostack_exec, hpx::no_stack(&stack_size_here)).get(),
        expected(thread_stacksize::nostack));
    HPX_TEST_EQ(
        hpx::async(nostack_exec, hpx::large_stack(&stack_size_here)).get(),
        expected(thread_stacksize::large));

    // with arguments, bound by deferred_call, and with the fork policy
    HPX_TEST_EQ(
        hpx::async(
            hpx::large_stack([](int i) { return stack_size_here() + i; }), 1)
            .get(),
        expected(thread_stacksize::large) + 1);
    hpx::execution::parallel_executor fork_exec(hpx::launch::fork);
    HPX_TEST_EQ(hpx::async(fork_exec, hpx::large_stack(&stack_size_here)).get(),
        expected(thread_stacksize::large));

    // The run_as_child hint creates the thread suspended, so that a parent
    // waiting on the future in get() can run it directly, on the parent's own
    // thread and stack (see stackless_direct_execution_7708). The thread gets
    // its stack size where it is created, which is what it runs with as a
    // thread of its own: waiting without get(), by polling as for post, lets
    // it run that way.
    hpx::threads::thread_schedule_hint child_hint;
    child_hint.runs_as_child_mode(
        hpx::threads::thread_execution_hint::run_as_child);
    auto const child_exec = hpx::execution::experimental::with_hint(
        hpx::execution::parallel_executor(), child_hint);
    auto const nostack_child_exec = hpx::execution::experimental::with_hint(
        hpx::execution::parallel_executor(thread_stacksize::nostack),
        child_hint);

    hpx::future<void> child;
    auto const async_on = [&child](auto const& exec) {
        return
            [&child, &exec](auto f) { child = hpx::async(exec, std::move(f)); };
    };

    HPX_TEST_EQ(posted_stack_size(large_stack, async_on(child_exec)),
        expected(thread_stacksize::large));
    child.get();

    // a function that needs no stack runs on a stack there as well, and an
    // executor that says nostack still runs the child stackless
    HPX_TEST_EQ(posted_stack_size(no_stack, async_on(child_exec)),
        expected(thread_stacksize::default_));
    child.get();
    HPX_TEST_EQ(posted_stack_size(plain, async_on(nostack_child_exec)),
        expected(thread_stacksize::nostack));
    child.get();
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    test_post();
    test_run_as_hpx_thread();
    test_thread();
    test_async();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
