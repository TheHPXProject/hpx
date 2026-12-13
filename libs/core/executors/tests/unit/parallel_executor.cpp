//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <iterator>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
hpx::thread::id test(int const passed_through)
{
    HPX_TEST_EQ(passed_through, 42);
    return hpx::this_thread::get_id();
}

void test_sync()
{
    using executor = hpx::execution::parallel_executor;

    executor exec;
    HPX_TEST(hpx::parallel::execution::sync_execute(exec, &test, 42) ==
        hpx::this_thread::get_id());
}

// With run_as_child, get() runs a task that no other worker has picked up yet
// on the waiting thread itself. Disable it where a test checks that the task
// ran on a new thread.
template <typename Executor>
decltype(auto) disable_run_as_child(Executor&& exec)
{
    auto hint = hpx::execution::experimental::get_hint(exec);
    hint.runs_as_child_mode(hpx::threads::thread_execution_hint::none);

    return hpx::experimental::prefer(hpx::execution::experimental::with_hint,
        HPX_FORWARD(Executor, exec), hint);
}

void test_async()
{
    using executor = hpx::execution::parallel_executor;

    executor exec;
    HPX_TEST(hpx::parallel::execution::async_execute(
                 disable_run_as_child(exec), &test, 42)
                 .get() != hpx::this_thread::get_id());
}

///////////////////////////////////////////////////////////////////////////////
hpx::thread::id test_f(hpx::future<void> f, int const passed_through)
{
    HPX_TEST(f.is_ready());    // make sure, future is ready

    f.get();    // propagate exceptions

    HPX_TEST_EQ(passed_through, 42);
    return hpx::this_thread::get_id();
}

void test_then()
{
    using executor = hpx::execution::parallel_executor;

    hpx::future<void> f = hpx::make_ready_future();

    executor exec;
    HPX_TEST(hpx::parallel::execution::then_execute(
                 disable_run_as_child(exec), &test_f, std::move(f), 42)
                 .get() != hpx::this_thread::get_id());
}

std::atomic<int> count_inline(0);

void bulk_test(
    int, hpx::thread::id const& tid, int const passed_through)    //-V813
{
    if (tid == hpx::this_thread::get_id())
    {
        ++count_inline;
    }
    HPX_TEST_EQ(passed_through, 42);
}

void test_bulk_sync()
{
    using executor = hpx::execution::parallel_executor;

    hpx::thread::id tid = hpx::this_thread::get_id();

    std::vector<int> v(107);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    executor exec;

    auto hint = hpx::execution::experimental::get_hint(exec);
    hint.sharing_mode(hpx::threads::thread_sharing_hint::do_not_share_function |
        hpx::threads::thread_sharing_hint::do_not_combine_tasks);
    auto no_sharing_exec = hpx::execution::to_hierarchical_spawning(
        hpx::execution::experimental::with_hint(exec, hint));

    count_inline.store(0);
    hpx::parallel::execution::bulk_sync_execute(
        no_sharing_exec, hpx::bind(&bulk_test, _1, tid, _2), v, 42);
    HPX_TEST_LTE(count_inline.load(), 1);

    count_inline.store(0);
    hpx::parallel::execution::bulk_sync_execute(
        no_sharing_exec, &bulk_test, v, tid, 42);
    HPX_TEST_LTE(count_inline.load(), 1);
}

///////////////////////////////////////////////////////////////////////////////
void test_bulk_async()
{
    using executor = hpx::execution::parallel_executor;

    hpx::thread::id tid = hpx::this_thread::get_id();

    std::vector<int> v(107);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    executor exec;

    count_inline.store(0);
    hpx::when_all(
        hpx::parallel::execution::bulk_async_execute(disable_run_as_child(exec),
            hpx::bind(&bulk_test, _1, tid, _2), v, 42))
        .get();
    HPX_TEST_LTE(count_inline.load(), 1);

    count_inline.store(0);
    hpx::when_all(hpx::parallel::execution::bulk_async_execute(
                      disable_run_as_child(exec), &bulk_test, v, tid, 42))
        .get();
    HPX_TEST_LTE(count_inline.load(), 1);
}

///////////////////////////////////////////////////////////////////////////////
void bulk_test_f(int, hpx::shared_future<void> const& f,
    hpx::thread::id const& tid,
    int const passed_through)    //-V813
{
    HPX_TEST(f.is_ready());    // make sure, future is ready

    f.get();    // propagate exceptions

    HPX_TEST_NEQ(tid, hpx::this_thread::get_id());
    HPX_TEST_EQ(passed_through, 42);
}

void test_bulk_then()
{
    using executor = hpx::execution::parallel_executor;

    hpx::thread::id tid = hpx::this_thread::get_id();

    std::vector<int> v(107);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;
    using hpx::placeholders::_3;

    hpx::shared_future<void> f = hpx::make_ready_future();

    executor exec;
    hpx::parallel::execution::bulk_then_execute(
        exec, hpx::bind(&bulk_test_f, _1, _2, tid, _3), v, f, 42)
        .get();
    hpx::parallel::execution::bulk_then_execute(
        exec, &bulk_test_f, v, f, tid, 42)
        .get();
}

void static_check_executor()
{
    using namespace hpx::traits;
    using executor = hpx::execution::parallel_executor;

    static_assert(
        is_one_way_executor_v<executor>, "is_one_way_executor_v<executor>");
    static_assert(is_never_blocking_one_way_executor_v<executor>,
        "is_never_blocking_one_way_executor_v<executor>");
    static_assert(
        is_two_way_executor_v<executor>, "is_two_way_executor_v<executor>");
    static_assert(is_bulk_two_way_executor_v<executor>,
        "is_bulk_two_way_executor_v<executor>");
}

void test_processing_mask()
{
    hpx::execution::parallel_executor exec;

    auto const pool = hpx::threads::detail::get_self_or_default_pool();
    auto const expected_mask =
        pool->get_used_processing_units(pool->get_os_thread_count(), false);

    // 1. Initial access returns the expected processing units mask
    auto const mask1 =
        hpx::execution::experimental::get_processing_units_mask(exec);
    HPX_TEST(mask1 == expected_mask);

    // 2. Repeated access returns the same mask
    auto const mask2 =
        hpx::execution::experimental::get_processing_units_mask(exec);
    HPX_TEST(mask2 == expected_mask);

    // 3. Copy construction preserves the observable mask behavior
    hpx::execution::parallel_executor exec_copy = exec;
    auto const mask3 =
        hpx::execution::experimental::get_processing_units_mask(exec_copy);
    HPX_TEST(mask3 == expected_mask);

    // 4. Copy assignment preserves the observable mask behavior
    hpx::execution::parallel_executor exec_assign;
    // Exercise the assignee before assignment to verify repeated use remains correct
    hpx::execution::experimental::get_processing_units_mask(exec_assign);

    // Assign from another executor and verify the resulting mask is still correct
    exec_assign = exec;
    auto const mask4 =
        hpx::execution::experimental::get_processing_units_mask(exec_assign);
    HPX_TEST(mask4 == expected_mask);

    // 5. Cores mask test
    {
        auto const expected_cores_mask =
            pool->get_used_processing_units(pool->get_os_thread_count(), true);
        auto const mask = hpx::execution::experimental::get_cores_mask(exec);
        HPX_TEST(mask == expected_cores_mask);
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_first_core()
{
    std::size_t const num_os_threads = hpx::get_os_thread_count();
    if (num_os_threads < 2)
    {
        return;
    }

    std::size_t const first_core = num_os_threads - 1;
    std::size_t const num_items =
        (std::min)(std::size_t(2), num_os_threads - 1);

    hpx::execution::parallel_executor base_exec;
    auto const exec_steal =
        hpx::execution::experimental::with_first_core(base_exec, first_core);

    hpx::threads::thread_schedule_hint no_steal_hint;
    no_steal_hint.sharing_mode(
        hpx::threads::thread_sharing_hint::do_not_share_function);
    auto const exec_no_steal =
        hpx::execution::experimental::with_hint(exec_steal, no_steal_hint);

    std::vector<int> shape(num_items);
    std::iota(shape.begin(), shape.end(), 0);

    auto run_checks = [&](auto const& exec) {
        std::atomic<std::size_t> count(0);
        hpx::parallel::execution::bulk_sync_execute(
            exec, [&](int) { ++count; }, shape);
        HPX_TEST_EQ(count.load(), num_items);

        auto res = hpx::parallel::execution::bulk_sync_execute(
            exec, [](int i) { return i + 1; }, shape);
        HPX_TEST_EQ(res.size(), num_items);
        for (std::size_t i = 0; i != num_items; ++i)
        {
            HPX_TEST_EQ(res[i], static_cast<int>(i + 1));
        }

        count.store(0);
        hpx::when_all(hpx::parallel::execution::bulk_async_execute(
            exec, [&](int) { ++count; }, shape))
            .get();
        HPX_TEST_EQ(count.load(), num_items);

        auto async_res = hpx::parallel::execution::bulk_async_execute(
            exec, [](int i) { return i + 2; }, shape)
            .get();
        HPX_TEST_EQ(async_res.size(), num_items);
        for (std::size_t i = 0; i != num_items; ++i)
        {
            HPX_TEST_EQ(async_res[i], static_cast<int>(i + 2));
        }
    };

    for (std::size_t caller = 0; caller != num_os_threads; ++caller)
    {
        auto const caller_exec = hpx::execution::experimental::with_hint(
            hpx::execution::experimental::with_priority(
                base_exec, hpx::threads::thread_priority::bound),
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(caller)));

        hpx::parallel::execution::async_execute(caller_exec, [&]() {
            HPX_TEST_EQ(hpx::get_local_worker_thread_num(), caller);
            run_checks(exec_steal);
            run_checks(exec_no_steal);
        }).get();
    }
}

int hpx_main()
{
    static_check_executor();

    test_sync();
    test_async();
    test_then();

    test_bulk_sync();
    test_bulk_async();
    test_bulk_then();

    test_processing_mask();
    test_first_core();

    return hpx::local::finalize();
}

int main(int const argc, char* argv[])
{
    // By default, this test should run on all available cores
    std::vector<std::string> const cfg = {"hpx.os_threads=all"};

    // Initialize and run HPX
    hpx::local::init_params init_args;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
