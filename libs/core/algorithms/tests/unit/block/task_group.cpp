//  Copyright (c) 2021-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/init.hpp>
#include <hpx/modules/algorithms.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
int fib(int n)
{
    if (n < 2)
    {
        return n;
    }

    int x = 0, y = 0;

    hpx::experimental::task_group g;
    g.run([&x, n] { x = fib(n - 1); });    // spawn a task
    g.run([&y, n] { y = fib(n - 2); });    // spawn another task
    g.wait();                              // wait for both tasks to complete

    return x + y;
}

void task_group_test1()
{
    HPX_TEST_EQ(fib(22), 17711);
}

///////////////////////////////////////////////////////////////////////////////
int fib1(int n)
{
    if (n < 2)
    {
        return n;
    }

    int x = 0, y = 0;

    hpx::experimental::task_group g;
    g.run([&x, n] { x = fib1(n - 1); });    // spawn a task
    g.wait();                               // wait for both tasks to complete

    // reuse the task group
    g.run([&y, n] { y = fib1(n - 2); });    // spawn another task
    g.wait();                               // wait for both tasks to complete

    return x + y;
}

void task_group_test1_reuse()
{
    HPX_TEST_EQ(fib(22), 17711);
}

///////////////////////////////////////////////////////////////////////////////
template <typename Executor>
int fib(Executor&& exec, int n)
{
    if (n < 2)
    {
        return n;
    }

    int x = 0, y = 0;

    hpx::experimental::task_group g;
    g.run(exec, [&](int n) { x = fib(exec, n); }, n - 1);
    g.run(exec, [&](int n) { y = fib(exec, n); }, n - 2);
    g.wait();    // wait for both tasks to complete

    return x + y;
}

void task_group_test2()
{
    HPX_TEST_EQ(fib(hpx::execution::parallel_executor{}, 22), 17711);
}

///////////////////////////////////////////////////////////////////////////////
void task_group_test3()
{
    bool throws_exception = true;
    bool caught_exception = false;
    try
    {
        hpx::experimental::task_group g;
        g.run([] { throw std::runtime_error("test1"); });
        g.run([] { throw std::runtime_error("test2"); });
        throws_exception = false;

        g.wait();    // rethrows after waiting for all tasks to finish
        HPX_TEST(false);
    }
    catch (hpx::exception_list const& l)
    {
        caught_exception = true;
        HPX_TEST_EQ(l.size(), std::size_t(2));
    }
    catch (...)
    {
        HPX_TEST(false);
    }
    HPX_TEST(!throws_exception);
    HPX_TEST(caught_exception);
}

///////////////////////////////////////////////////////////////////////////////
void task_group_test_reuse_after_exception()
{
    hpx::experimental::task_group g;

    g.run([] { throw std::runtime_error("test1"); });
    bool caught_exception = false;
    try
    {
        g.wait();
        HPX_TEST(false);
    }
    catch (hpx::exception_list const& l)
    {
        caught_exception = true;
        HPX_TEST_EQ(l.size(), std::size_t(1));
    }
    catch (...)
    {
        HPX_TEST(false);
    }
    HPX_TEST(caught_exception);

    bool executed = false;
    g.run([&executed] { executed = true; });
    g.wait();
    HPX_TEST(executed);

    g.run([] { throw std::runtime_error("test2"); });
    caught_exception = false;
    try
    {
        g.wait();
        HPX_TEST(false);
    }
    catch (hpx::exception_list const& l)
    {
        caught_exception = true;
        HPX_TEST_EQ(l.size(), std::size_t(1));
    }
    catch (...)
    {
        HPX_TEST(false);
    }
    HPX_TEST(caught_exception);

    executed = false;
    g.run([&executed] { executed = true; });
    g.wait();
    HPX_TEST(executed);
}

///////////////////////////////////////////////////////////////////////////////
void task_group_test_scheduler()
{
    hpx::execution::experimental::thread_pool_scheduler sched{};
    hpx::experimental::task_group g;
    std::atomic<bool> executed{false};

    g.run(sched, [&]() { executed = true; });
    g.wait();

    HPX_TEST(executed);
}

///////////////////////////////////////////////////////////////////////////////
void task_group_test_scheduler_exception()
{
    bool throws_exception = true;
    bool caught_exception = false;
    try
    {
        hpx::experimental::task_group g;
        hpx::execution::experimental::thread_pool_scheduler sched{};
        g.run(sched, [] { throw std::runtime_error("test1"); });
        g.run(sched, [] { throw std::runtime_error("test2"); });
        throws_exception = false;

        g.wait();    // rethrows after waiting for all tasks to finish
        HPX_TEST(false);
    }
    catch (hpx::exception_list const& l)
    {
        caught_exception = true;
        HPX_TEST_EQ(l.size(), std::size_t(2));
    }
    catch (...)
    {
        HPX_TEST(false);
    }
    HPX_TEST(!throws_exception);
    HPX_TEST(caught_exception);
}

///////////////////////////////////////////////////////////////////////////////
struct failing_scheduler
{
    friend constexpr bool operator==(
        failing_scheduler const&, failing_scheduler const&) noexcept
    {
        return true;
    }
    friend constexpr bool operator!=(
        failing_scheduler const&, failing_scheduler const&) noexcept
    {
        return false;
    }

    auto schedule() const noexcept
    {
        return hpx::execution::experimental::just_error(
            std::make_exception_ptr(std::runtime_error("scheduler error")));
    }
};

struct stopped_scheduler
{
    friend constexpr bool operator==(
        stopped_scheduler const&, stopped_scheduler const&) noexcept
    {
        return true;
    }
    friend constexpr bool operator!=(
        stopped_scheduler const&, stopped_scheduler const&) noexcept
    {
        return false;
    }

    auto schedule() const noexcept
    {
        return hpx::execution::experimental::just_stopped();
    }
};

void task_group_test_scheduler_error_stopped()
{
    // Test scheduler returning error
    {
        bool throws_exception = true;
        bool caught_exception = false;
        try
        {
            hpx::experimental::task_group g;
            failing_scheduler sched{};
            g.run(sched, [] {});
            throws_exception = false;

            g.wait();    // should not hang
            HPX_TEST(false);
        }
        catch (hpx::exception_list const& l)
        {
            caught_exception = true;
            HPX_TEST_EQ(l.size(), std::size_t(1));
        }
        catch (...)
        {
            HPX_TEST(false);
        }
        HPX_TEST(!throws_exception);
        HPX_TEST(caught_exception);
    }

    // Test scheduler returning stopped
    {
        hpx::experimental::task_group g;
        stopped_scheduler sched{};
        g.run(sched, [] {});
        g.wait();    // should not hang
    }
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    task_group_test1();
    task_group_test1_reuse();
    task_group_test2();
    task_group_test3();
    task_group_test_reuse_after_exception();
    task_group_test_scheduler();
    task_group_test_scheduler_exception();
    task_group_test_scheduler_error_stopped();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // By default this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.cfg = cfg;
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
