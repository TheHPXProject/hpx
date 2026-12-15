//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Single tasks returning void on the fork-join executors: then_execute,
// async_execute (and hpx::async), post, sync_execute, future::then and
// hpx::dataflow. A continuation runs on the thread that makes its predecessor
// ready, which may be a worker thread of a running region of the same
// executor.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>

namespace ex = hpx::parallel::execution;
using hpx::execution::experimental::fork_join_executor;
using hpx::execution::experimental::shared_suspending_fork_join_executor;
using hpx::execution::experimental::suspending_fork_join_executor;

// The traits say what the executors expose: all of them run single tasks
// (sync_execute, async_execute), the fork_join_executor and the shared
// suspending_fork_join_executor have post().
static_assert(hpx::traits::is_one_way_executor_v<fork_join_executor>);
static_assert(hpx::traits::is_two_way_executor_v<fork_join_executor>);
static_assert(
    hpx::traits::is_never_blocking_one_way_executor_v<fork_join_executor>);
static_assert(!hpx::traits::is_never_blocking_one_way_executor_v<
    suspending_fork_join_executor>);
static_assert(hpx::traits::is_never_blocking_one_way_executor_v<
    shared_suspending_fork_join_executor>);

///////////////////////////////////////////////////////////////////////////////
template <typename Executor>
void test_then_execute(Executor& exec)
{
    // ready predecessor
    {
        std::atomic<int> result(0);
        hpx::future<void> g = ex::then_execute(
            exec, [&](hpx::future<int>&& v) { result = v.get() + 1; },
            hpx::make_ready_future(41));
        g.get();
        HPX_TEST_EQ(result.load(), 42);
    }

    // additional arguments
    {
        std::atomic<int> result(0);
        hpx::future<void> g = ex::then_execute(
            exec,
            [&](hpx::future<int>&& v, int a, std::string const& b) {
                result = v.get() + a + static_cast<int>(b.size());
            },
            hpx::make_ready_future(1), 2, std::string("abc"));
        g.get();
        HPX_TEST_EQ(result.load(), 6);
    }

    // predecessor made ready later by a single task on the executor
    {
        std::atomic<int> result(0);
        hpx::promise<int> p;
        hpx::future<void> g = ex::then_execute(
            exec, [&](hpx::future<int>&& v) { result = v.get() * 2; },
            p.get_future());
        hpx::future<void> setter = hpx::async(exec, [&p] { p.set_value(21); });
        g.get();
        setter.get();
        HPX_TEST_EQ(result.load(), 42);
    }

    // the continuation throws
    {
        hpx::future<void> g = ex::then_execute(
            exec,
            [](hpx::future<int>&&) {
                throw std::runtime_error("then_execute");
            },
            hpx::make_ready_future(1));
        HPX_TEST_THROW(g.get(), std::runtime_error);
    }

    // the predecessor holds an exception
    {
        hpx::future<void> g = ex::then_execute(
            exec, [](hpx::future<int>&& v) { v.get(); },
            hpx::make_exceptional_future<int>(std::logic_error("predecessor")));
        HPX_TEST_THROW(g.get(), std::logic_error);
    }
}

template <typename Executor>
void test_async(Executor& exec)
{
    {
        std::atomic<int> result(0);
        hpx::future<void> f =
            ex::async_execute(exec, [&](int i) { result = i + 1; }, 41);
        f.get();
        HPX_TEST_EQ(result.load(), 42);
    }

    {
        std::atomic<int> result(0);
        hpx::future<void> f =
            hpx::async(exec, [&](int i) { result = i + 1; }, 41);
        f.get();
        HPX_TEST_EQ(result.load(), 42);
    }

    // exceptions end up in the returned future
    {
        hpx::future<void> f =
            hpx::async(exec, [] { throw std::runtime_error("async"); });
        HPX_TEST_THROW(f.get(), std::runtime_error);
    }
}

template <typename Executor>
void test_sync_post(Executor& exec)
{
    {
        std::atomic<int> result(0);
        ex::sync_execute(exec, [&](int i) { result = i + 1; }, 41);
        HPX_TEST_EQ(result.load(), 42);
    }

    {
        std::atomic<int> result(0);
        hpx::sync(exec, [&](int i) { result = i + 1; }, 41);
        HPX_TEST_EQ(result.load(), 42);
    }

    HPX_TEST_THROW(
        ex::sync_execute(exec, [] { throw std::runtime_error("sync"); }),
        std::runtime_error);

    {
        hpx::promise<int> p;
        hpx::future<int> f = p.get_future();
        ex::post(exec, [&p](int i) { p.set_value(i); }, 42);
        HPX_TEST_EQ(f.get(), 42);
    }

    {
        hpx::promise<int> p;
        hpx::future<int> f = p.get_future();
        hpx::post(exec, [&p](int i) { p.set_value(i); }, 43);
        HPX_TEST_EQ(f.get(), 43);
    }
}

template <typename Executor>
void test_future_then(Executor& exec)
{
    {
        std::atomic<int> result(0);
        hpx::future<void> g = hpx::make_ready_future(41).then(
            exec, [&](hpx::future<int>&& v) { result = v.get() + 1; });
        g.get();
        HPX_TEST_EQ(result.load(), 42);
    }

    {
        hpx::future<void> g = hpx::make_ready_future(1).then(
            exec, [](hpx::future<int>&&) { throw std::runtime_error("then"); });
        HPX_TEST_THROW(g.get(), std::runtime_error);
    }
}

template <typename Executor>
void test_dataflow(Executor& exec)
{
    {
        std::atomic<int> result(0);
        hpx::shared_future<int> a = hpx::make_ready_future(20);
        hpx::future<void> r = hpx::dataflow(
            exec,
            [&](hpx::shared_future<int> const& x, hpx::future<int>&& y) {
                result = x.get() + y.get();
            },
            a, hpx::make_ready_future(22));
        r.get();
        HPX_TEST_EQ(result.load(), 42);
    }

    // predecessors made ready later by single tasks on the executor
    {
        std::atomic<int> result(0);
        hpx::promise<int> p1, p2;
        hpx::future<void> r = hpx::dataflow(
            exec,
            [&](hpx::future<int>&& x, hpx::future<int>&& y) {
                result = x.get() + y.get();
            },
            p1.get_future(), p2.get_future());
        hpx::future<void> s1 = hpx::async(exec, [&p1] { p1.set_value(40); });
        hpx::future<void> s2 = hpx::async(exec, [&p2] { p2.set_value(2); });
        r.get();
        s1.get();
        s2.get();
        HPX_TEST_EQ(result.load(), 42);
    }

    // the function throws
    {
        hpx::future<void> r = hpx::dataflow(
            exec,
            [](hpx::future<int>&&) { throw std::runtime_error("dataflow"); },
            hpx::make_ready_future(1));
        HPX_TEST_THROW(r.get(), std::runtime_error);
    }

    // a predecessor holds an exception
    {
        hpx::future<void> r = hpx::dataflow(
            exec, [](hpx::future<int>&& x) { x.get(); },
            hpx::make_exceptional_future<int>(std::logic_error("dataflow")));
        HPX_TEST_THROW(r.get(), std::logic_error);
    }
}

///////////////////////////////////////////////////////////////////////////////
// The predecessors become ready on the threads of a running region of the
// executor itself: the continuations run there (on these threads for the
// executors that aren't shared, so they are done when the region is done).
template <typename Executor>
void test_ready_in_region(Executor& exec, bool continuations_run_inline)
{
    constexpr std::size_t num_indices = 16;

    std::atomic<int> then_value(0);
    std::atomic<int> dataflow_value(0);
    std::atomic<int> future_then_value(0);

    hpx::promise<int> p_then;
    hpx::promise<int> p_dataflow;
    hpx::promise<int> p_throw;
    hpx::promise<int> p_future_then;

    hpx::future<void> then_result = ex::then_execute(
        exec, [&](hpx::future<int>&& v) { then_value = v.get() + 1; },
        p_then.get_future());

    hpx::future<void> dataflow_result = hpx::dataflow(
        exec,
        [&](hpx::future<int>&& v, int a) { dataflow_value = v.get() + a; },
        p_dataflow.get_future(), 2);

    hpx::future<void> throw_result = ex::then_execute(
        exec, [](hpx::future<int>&&) { throw std::runtime_error("region"); },
        p_throw.get_future());

    hpx::future<void> future_then_result = p_future_then.get_future().then(
        exec, [&](hpx::future<int>&& v) { future_then_value = v.get() * 2; });

    ex::bulk_sync_execute(
        exec,
        [&](std::size_t i) {
            switch (i)
            {
            case 1:
                p_then.set_value(41);
                break;
            case num_indices / 2:
                p_dataflow.set_value(40);
                break;
            case num_indices - 3:
                p_throw.set_value(0);
                break;
            case num_indices - 1:
                p_future_then.set_value(21);
                break;
            default:
                break;
            }
        },
        hpx::util::counting_shape(num_indices));

    if (continuations_run_inline)
    {
        HPX_TEST(then_result.is_ready());
        HPX_TEST(dataflow_result.is_ready());
        HPX_TEST(throw_result.is_ready());
        HPX_TEST(future_then_result.is_ready());
    }

    then_result.get();
    dataflow_result.get();
    HPX_TEST_THROW(throw_result.get(), std::runtime_error);
    future_then_result.get();

    HPX_TEST_EQ(then_value.load(), 42);
    HPX_TEST_EQ(dataflow_value.load(), 42);
    HPX_TEST_EQ(future_then_value.load(), 42);

    // the executor is still usable
    std::atomic<std::size_t> count(0);
    ex::bulk_sync_execute(
        exec, [&](std::size_t) { ++count; },
        hpx::util::counting_shape(num_indices));
    HPX_TEST_EQ(count.load(), num_indices);
}

// A region of the executor runs a single task on the same executor from
// inside the region (as a continuation does).
template <typename Executor>
void test_single_task_in_region(Executor& exec)
{
    constexpr std::size_t num_indices = 8;
    std::atomic<std::size_t> sum(0);

    ex::bulk_sync_execute(
        exec,
        [&](std::size_t i) {
            ex::sync_execute(exec, [&](std::size_t j) { sum += j; }, i);
            hpx::async(exec, [&] { ++sum; }).get();
        },
        hpx::util::counting_shape(num_indices));

    // 0 + 1 + ... + 7 plus one per index
    HPX_TEST_EQ(sum.load(), std::size_t(28) + num_indices);
}

// A single task started outside of a region runs as a region of its own on
// one of the executor's worker threads, not on the calling thread (if the
// executor has more than one).
void test_single_task_region(fork_join_executor& exec)
{
    if (hpx::get_num_worker_threads() < 2)
    {
        return;
    }

    std::size_t const caller = hpx::get_worker_thread_num();

    std::size_t worker = caller;
    ex::sync_execute(exec, [&] { worker = hpx::get_worker_thread_num(); });
    HPX_TEST_NEQ(worker, caller);

    worker = caller;
    ex::async_execute(exec, [&] {
        worker = hpx::get_worker_thread_num();
    }).get();
    HPX_TEST_NEQ(worker, caller);
}

// The arguments are bound by value and passed on as rvalues, unless they are
// wrapped in std::ref.
void test_bound_arguments(fork_join_executor& exec)
{
    int n = 41;
    int result = 0;

    ex::sync_execute(exec, [&](int&& i) { result = i + 1; }, n);
    HPX_TEST_EQ(result, 42);

    ex::async_execute(exec, [&](int&& i) { result = i + 2; }, n).get();
    HPX_TEST_EQ(result, 43);

    ex::sync_execute(exec, [](int& i) { ++i; }, std::ref(n));
    HPX_TEST_EQ(n, 42);

    ex::async_execute(exec, [](int& i) { ++i; }, std::ref(n)).get();
    HPX_TEST_EQ(n, 43);
}

template <typename Executor>
void test_executor(Executor& exec, bool continuations_run_inline)
{
    test_then_execute(exec);
    test_async(exec);
    test_sync_post(exec);
    test_future_then(exec);
    test_dataflow(exec);
    test_ready_in_region(exec, continuations_run_inline);
    test_single_task_in_region(exec);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    {
        fork_join_executor exec;
        test_executor(exec, true);
        test_single_task_region(exec);
        test_bound_arguments(exec);
    }

    {
        fork_join_executor exec(hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::small_,
            fork_join_executor::loop_schedule::static_);
        test_executor(exec, true);
        test_single_task_region(exec);
    }

    {
        suspending_fork_join_executor exec;
        test_executor(exec, true);
    }

    {
        shared_suspending_fork_join_executor exec;
        test_executor(exec, false);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
