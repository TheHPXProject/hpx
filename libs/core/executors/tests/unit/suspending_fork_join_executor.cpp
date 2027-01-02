//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The tests of fork_join_executor, run with suspending_fork_join_executor,
// and tests of what is particular to suspending_fork_join_executor (lazy
// initialization, callers outside the executor's PUs).

#include <hpx/algorithm.hpp>
#include <hpx/chrono.hpp>
#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/latch.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/thread.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <istream>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

using hpx::execution::experimental::suspending_fork_join_executor;

static std::atomic<std::size_t> count1{0};
static std::atomic<std::size_t> count2{0};
static std::atomic<std::size_t> count3{0};
static std::atomic<std::size_t> count4{0};

///////////////////////////////////////////////////////////////////////////////
template <typename... ExecutorArgs>
void test_processing_mask(ExecutorArgs&&... args)
{
    std::cerr << "test_processing_mask\n";

    auto const& rp = hpx::resource::get_partitioner();
    auto const& expected_mask =
        rp.get_used_pus_mask(hpx::get_worker_thread_num());

    suspending_fork_join_executor exec{
        expected_mask, std::forward<ExecutorArgs>(args)...};
    auto const pus_mask =
        hpx::execution::experimental::get_processing_units_mask(exec);
    HPX_TEST(pus_mask == expected_mask);

    auto const cores_mask = hpx::execution::experimental::get_cores_mask(exec);
    HPX_TEST(cores_mask == expected_mask);

    auto const expected_pu_count = hpx::threads::count(pus_mask);
    HPX_TEST_EQ(expected_pu_count, hpx::threads::count(expected_mask));

    auto const pu_count =
        hpx::execution::experimental::processing_units_count(exec);
    HPX_TEST_EQ(pu_count, expected_pu_count);

    auto const first_core = hpx::execution::experimental::get_first_core(exec);
    HPX_TEST_EQ(first_core, hpx::threads::find_first(expected_mask));
}

///////////////////////////////////////////////////////////////////////////////
void bulk_test(int, int passed_through)    //-V813
{
    ++count1;
    HPX_TEST_EQ(passed_through, 42);
}

template <typename... ExecutorArgs>
void test_bulk_sync(ExecutorArgs&&... args)
{
    std::cerr << "test_bulk_sync\n";

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};
    hpx::parallel::execution::bulk_sync_execute(
        exec, hpx::bind(&bulk_test, _1, _2), v, 42);
    HPX_TEST_EQ(count1.load(), n);

    hpx::parallel::execution::bulk_sync_execute(exec, &bulk_test, v, 42);
    HPX_TEST_EQ(count1.load(), 2 * n);
}

template <typename... ExecutorArgs>
void test_bulk_async(ExecutorArgs&&... args)
{
    std::cerr << "test_bulk_async\n";

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};
    hpx::when_all(hpx::parallel::execution::bulk_async_execute(
                      exec, hpx::bind(&bulk_test, _1, _2), v, 42))
        .get();
    HPX_TEST_EQ(count1.load(), n);

    hpx::when_all(
        hpx::parallel::execution::bulk_async_execute(exec, &bulk_test, v, 42))
        .get();
    HPX_TEST_EQ(count1.load(), 2 * n);
}

///////////////////////////////////////////////////////////////////////////////
int bulk_test_with_result(int val, int passed_through)    //-V813
{
    ++count1;
    HPX_TEST_EQ(passed_through, 42);
    return val;
}

template <typename... ExecutorArgs>
void test_bulk_sync_with_result(ExecutorArgs&&... args)
{
    std::cerr << "test_bulk_sync_with_result\n";

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};
    std::vector<int> const result1 =
        hpx::parallel::execution::bulk_sync_execute(
            exec, hpx::bind(&bulk_test_with_result, _1, _2), v, 42);
    HPX_TEST_EQ(count1.load(), n);
    HPX_TEST(result1 == v);

    std::vector<int> const result2 =
        hpx::parallel::execution::bulk_sync_execute(
            exec, &bulk_test_with_result, v, 42);
    HPX_TEST_EQ(count1.load(), 2 * n);
    HPX_TEST(result2 == v);
}

template <typename... ExecutorArgs>
void test_bulk_async_with_result(ExecutorArgs&&... args)
{
    std::cerr << "test_bulk_async_with_result\n";

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    std::iota(std::begin(v), std::end(v), std::rand());

    using hpx::placeholders::_1;
    using hpx::placeholders::_2;

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};
    std::vector<int> const result1 =
        hpx::parallel::execution::bulk_async_execute(
            exec, hpx::bind(&bulk_test_with_result, _1, _2), v, 42)
            .get();
    HPX_TEST_EQ(count1.load(), n);
    HPX_TEST(result1 == v);

    std::vector<int> const result2 =
        hpx::parallel::execution::bulk_async_execute(
            exec, &bulk_test_with_result, v, 42)
            .get();
    HPX_TEST_EQ(count1.load(), 2 * n);
    HPX_TEST(result2 == v);
}

///////////////////////////////////////////////////////////////////////////////
void bulk_test_exception(int, int passed_through)    //-V813
{
    HPX_TEST_EQ(passed_through, 42);
    throw std::runtime_error("test");
}

template <typename... ExecutorArgs>
void test_bulk_sync_exception(ExecutorArgs&&... args)
{
    std::cerr << "test_bulk_sync_exception\n";

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    std::iota(std::begin(v), std::end(v), std::rand());

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};
    bool caught_exception = false;
    try
    {
        hpx::parallel::execution::bulk_sync_execute(
            exec, &bulk_test_exception, v, 42);

        HPX_TEST(false);
    }
    catch (std::runtime_error const& /*e*/)
    {
        caught_exception = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

template <typename... ExecutorArgs>
void test_bulk_async_exception(ExecutorArgs&&... args)
{
    std::cerr << "test_bulk_async_exception\n";

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    std::iota(std::begin(v), std::end(v), std::rand());

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};
    bool caught_exception = false;
    try
    {
        auto r = hpx::parallel::execution::bulk_async_execute(
            exec, &bulk_test_exception, v, 42);
        r.get();

        HPX_TEST(false);
    }
    catch (std::runtime_error const& /*e*/)
    {
        caught_exception = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

///////////////////////////////////////////////////////////////////////////////
int bulk_test_exception_with_result(int, int passed_through)    //-V813
{
    HPX_TEST_EQ(passed_through, 42);
    throw std::runtime_error("test");
}

template <typename... ExecutorArgs>
void test_bulk_sync_exception_with_result(ExecutorArgs&&... args)
{
    std::cerr << "test_bulk_sync_exception_with_result\n";

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    std::iota(std::begin(v), std::end(v), std::rand());

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};
    bool caught_exception = false;
    try
    {
        [[maybe_unused]] std::vector<int> const result =
            hpx::parallel::execution::bulk_sync_execute(
                exec, &bulk_test_exception_with_result, v, 42);

        HPX_TEST(false);
    }
    catch (std::runtime_error const& /*e*/)
    {
        caught_exception = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

template <typename... ExecutorArgs>
void test_bulk_async_exception_with_result(ExecutorArgs&&... args)
{
    std::cerr << "test_bulk_async_exception_with_result\n";

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    std::iota(std::begin(v), std::end(v), std::rand());

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};
    bool caught_exception = false;
    try
    {
        auto r = hpx::parallel::execution::bulk_async_execute(
            exec, &bulk_test_exception_with_result, v, 42);
        [[maybe_unused]] std::vector<int> const result = r.get();

        HPX_TEST(false);
    }
    catch (std::runtime_error const& /*e*/)
    {
        caught_exception = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

///////////////////////////////////////////////////////////////////////////////
template <typename... ExecutorArgs>
void test_invoke_sync_homogeneous(ExecutorArgs&&... args)
{
    std::cerr << "test_invoke_sync_homogeneous\n";

    auto f1 = [] { ++count1; };

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};

    count1 = 0;
    hpx::parallel::execution::sync_invoke(exec, f1);
    HPX_TEST_EQ(count1.load(), static_cast<std::size_t>(1));

    count1 = 0;
    hpx::parallel::execution::sync_invoke(exec, f1, f1);
    HPX_TEST_EQ(count1.load(), static_cast<std::size_t>(2));

    count1 = 0;
    hpx::parallel::execution::sync_invoke(exec, f1, f1, f1, f1, f1);
    HPX_TEST_EQ(count1.load(), static_cast<std::size_t>(5));

    count1 = 0;
    hpx::parallel::execution::sync_invoke(
        exec, f1, f1, f1, f1, f1, f1, f1, f1, f1, f1, f1);
    HPX_TEST_EQ(count1.load(), static_cast<std::size_t>(11));
}

template <typename... ExecutorArgs>
void test_invoke_sync(ExecutorArgs&&... args)
{
    std::cerr << "test_invoke_sync\n";

    auto f1 = [] { ++count1; };
    auto f2 = [] { ++count2; };
    auto f3 = [] { ++count3; };
    auto f4 = [] { ++count4; };

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};

    count1 = 0;
    hpx::parallel::execution::sync_invoke(exec, f1);
    HPX_TEST_EQ(count1.load(), static_cast<std::size_t>(1));

    count1 = 0;
    count2 = 0;
    hpx::parallel::execution::sync_invoke(exec, f1, f2);
    HPX_TEST_EQ(count1.load(), static_cast<std::size_t>(1));
    HPX_TEST_EQ(count2.load(), static_cast<std::size_t>(1));

    count1 = 0;
    count2 = 0;
    count3 = 0;
    count4 = 0;
    hpx::parallel::execution::sync_invoke(exec, f1, f2, f3, f4, f1);
    HPX_TEST_EQ(count1.load(), static_cast<std::size_t>(2));
    HPX_TEST_EQ(count2.load(), static_cast<std::size_t>(1));
    HPX_TEST_EQ(count3.load(), static_cast<std::size_t>(1));
    HPX_TEST_EQ(count4.load(), static_cast<std::size_t>(1));

    count1 = 0;
    count2 = 0;
    count3 = 0;
    count4 = 0;
    hpx::parallel::execution::sync_invoke(
        exec, f1, f2, f3, f4, f1, f4, f1, f2, f3, f4, f1);
    HPX_TEST_EQ(count1.load(), static_cast<std::size_t>(4));
    HPX_TEST_EQ(count2.load(), static_cast<std::size_t>(2));
    HPX_TEST_EQ(count3.load(), static_cast<std::size_t>(2));
    HPX_TEST_EQ(count4.load(), static_cast<std::size_t>(3));
}

template <typename... ExecutorArgs>
void test_invoke_sync_homogeneous_exception(ExecutorArgs&&... args)
{
    std::cerr << "test_invoke_sync_homogeneous_exception\n";

    auto f1 = [] { throw std::runtime_error("test"); };

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};

    bool caught_exception = false;
    try
    {
        hpx::parallel::execution::sync_invoke(exec, f1, f1, f1);
        HPX_TEST(false);
    }
    catch (std::runtime_error const& /*e*/)
    {
        caught_exception = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

template <typename... ExecutorArgs>
void test_invoke_sync_exception(ExecutorArgs&&... args)
{
    std::cerr << "test_invoke_sync_exception\n";

    auto f1 = [] {};
    auto f2 = [] { throw std::runtime_error("test"); };

    suspending_fork_join_executor exec{std::forward<ExecutorArgs>(args)...};

    bool caught_exception = false;
    try
    {
        hpx::parallel::execution::sync_invoke(exec, f1, f2);
        HPX_TEST(false);
    }
    catch (std::runtime_error const& /*e*/)
    {
        caught_exception = true;
    }
    catch (...)
    {
        HPX_TEST(false);
    }

    HPX_TEST(caught_exception);
}

void static_check_executor()
{
    using namespace hpx::traits;

    static_assert(is_bulk_one_way_executor_v<suspending_fork_join_executor>,
        "is_bulk_one_way_executor_v<suspending_fork_join_executor>");
    static_assert(is_bulk_two_way_executor_v<suspending_fork_join_executor>,
        "is_bulk_two_way_executor_v<suspending_fork_join_executor>");
    static_assert(is_one_way_executor_v<suspending_fork_join_executor>,
        "is_one_way_executor_v<suspending_fork_join_executor>");
    static_assert(is_two_way_executor_v<suspending_fork_join_executor>,
        "is_two_way_executor_v<suspending_fork_join_executor>");
}

// async_execute runs the task as a region of one index and returns a ready
// future
void test_async_execute()
{
    suspending_fork_join_executor const exec;

    hpx::future<int> f = hpx::parallel::execution::async_execute(
        exec, [](int i) { return i + 1; }, 41);
    HPX_TEST(f.is_ready());
    HPX_TEST_EQ(f.get(), 42);

    std::atomic<int> calls{0};
    hpx::future<void> g =
        hpx::parallel::execution::async_execute(exec, [&] { ++calls; });
    HPX_TEST(g.is_ready());
    g.get();
    HPX_TEST_EQ(calls.load(), 1);

    hpx::future<void> h = hpx::parallel::execution::async_execute(
        exec, [] { throw std::runtime_error("test"); });
    HPX_TEST(h.is_ready());
    bool caught_exception = false;
    try
    {
        h.get();
    }
    catch (std::runtime_error const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);
}

// sync_execute runs the task on the calling thread, and a loop that gets one
// chunk takes that path instead of running a region
void test_sync_execute()
{
    suspending_fork_join_executor const exec;

    auto const caller = std::this_thread::get_id();
    int const result = hpx::parallel::execution::sync_execute(
        exec,
        [&](int i) {
            HPX_TEST(std::this_thread::get_id() == caller);
            return i + 1;
        },
        41);
    HPX_TEST_EQ(result, 42);

    std::vector<int> v(10, 1);
    std::atomic<std::size_t> others{0};
    hpx::for_each(hpx::execution::par.on(exec).with(
                      hpx::execution::experimental::static_chunk_size(10),
                      hpx::execution::experimental::num_cores(1)),
        v.begin(), v.end(), [&](int& x) {
            if (std::this_thread::get_id() != caller)
            {
                ++others;
            }
            ++x;
        });
    HPX_TEST_EQ(others.load(), std::size_t(0));
    HPX_TEST(std::all_of(v.begin(), v.end(), [](int x) { return x == 2; }));
}

// The executors ask for the minimal run time of a chunk configured for them
// (hpx.task_size_chunk_size.<executor>[.<pool size>]), for the number of
// their PUs, else the default of their kind (1 us, as no global value is
// configured).
void test_min_chunk_time()
{
    using namespace std::chrono_literals;
    namespace ex = hpx::execution::experimental;

    suspending_fork_join_executor const exec;
    ex::shared_suspending_fork_join_executor const shared;
    std::size_t const num_pus =
        hpx::threads::count(ex::get_processing_units_mask(exec));
    auto const default_time = 1us;

    HPX_TEST(ex::get_chunking_costs(exec).min_chunk_time == default_time);
    HPX_TEST(ex::get_chunking_costs(shared).min_chunk_time == default_time);

    // both read hpx.task_size_chunk_size.suspending_fork_join
    ex::detail::set_executor_min_chunk_times(
        {{"suspending_fork_join", 0, 400ns},
            {"suspending_fork_join", num_pus, 300ns}});
    HPX_TEST(ex::get_chunking_costs(exec).min_chunk_time == 300ns);
    HPX_TEST(ex::get_chunking_costs(shared).min_chunk_time == 300ns);

    // a configured value replaces the defaults of the kind as a set: the
    // costs not configured are the global ones (none)
    HPX_TEST(ex::get_chunking_costs(exec).core_cost == 0ns);
    HPX_TEST(ex::get_chunking_costs(exec).start_cost == 0ns);

    // task_size_chunk_size makes chunks of at least 300 ns for exec
    ex::task_size_chunk_size const params;
    HPX_TEST_EQ(params.get_chunk_size(exec, 100ns, 2, 20), std::size_t(3));

    ex::detail::set_executor_min_chunk_times({});
    HPX_TEST(ex::get_chunking_costs(exec).min_chunk_time == default_time);
    HPX_TEST(ex::get_chunking_costs(exec).core_cost == 230ns);
    HPX_TEST(ex::get_chunking_costs(exec).start_cost == 3us);
}

void test_executor(hpx::threads::thread_priority priority,
    hpx::threads::thread_stacksize stacksize,
    suspending_fork_join_executor::loop_schedule schedule,
    std::chrono::nanoseconds spin_duration)
{
    std::cerr << "testing suspending_fork_join_executor with priority = "
              << priority << ", stacksize = " << stacksize
              << ", schedule = " << schedule
              << ", spin duration = " << spin_duration.count() << " ns\n";

    auto const args =
        std::make_tuple(priority, stacksize, schedule, spin_duration);
    auto run = [&](auto f) { std::apply(f, args); };

    run([](auto... a) { test_bulk_sync(a...); });
    run([](auto... a) { test_bulk_async(a...); });
    run([](auto... a) { test_bulk_sync_exception(a...); });
    run([](auto... a) { test_bulk_async_exception(a...); });

    run([](auto... a) { test_bulk_sync_with_result(a...); });
    run([](auto... a) { test_bulk_async_with_result(a...); });
    run([](auto... a) { test_bulk_sync_exception_with_result(a...); });
    run([](auto... a) { test_bulk_async_exception_with_result(a...); });

    run([](auto... a) { test_invoke_sync_homogeneous(a...); });
    run([](auto... a) { test_invoke_sync(a...); });
    run([](auto... a) { test_invoke_sync_homogeneous_exception(a...); });
    run([](auto... a) { test_invoke_sync_exception(a...); });

    run([](auto... a) { test_processing_mask(a...); });
}

void test_static_large_range()
{
    // Regression test for #6922
    // Strategy- Sums indices straddling UINT32_MAX and compare
    // against closed-form expected arithmetic sum.

    suspending_fork_join_executor exec;

    auto const uint32_max =
        static_cast<std::size_t>((std::numeric_limits<std::uint32_t>::max)());

    std::size_t const low = uint32_max - 500;
    std::size_t const high = uint32_max + 500;

    // sum of integers [lo, hi) = n*(lo + hi - 1)/2
    std::size_t const n = high - low;
    std::size_t const expected_sum = n * (low + high - 1) / 2;

    std::atomic<std::size_t> sum{0};

    hpx::for_each(hpx::execution::par.on(exec),
        hpx::util::counting_iterator<std::size_t>(low),
        hpx::util::counting_iterator<std::size_t>(high),
        [&sum](std::size_t i) { sum.fetch_add(i, std::memory_order_relaxed); });

    HPX_TEST_EQ(sum.load(), expected_sum);
}

///////////////////////////////////////////////////////////////////////////////
// A shape whose iterators have no random access and count their steps
struct counting_steps_shape
{
    struct iterator
    {
        using iterator_category = std::forward_iterator_tag;
        using value_type = std::size_t;
        using difference_type = std::ptrdiff_t;
        using pointer = std::size_t const*;
        using reference = std::size_t const&;

        reference operator*() const
        {
            return value;
        }
        iterator& operator++()
        {
            ++value;
            ++*steps;
            return *this;
        }
        iterator operator++(int)
        {
            iterator const it = *this;
            ++*this;
            return it;
        }
        bool operator==(iterator const& rhs) const
        {
            return value == rhs.value;
        }

        std::size_t value = 0;
        std::atomic<std::size_t>* steps = nullptr;
    };

    using const_iterator = iterator;
    using value_type = std::size_t;

    iterator begin() const
    {
        return {0, steps};
    }
    iterator end() const
    {
        return {count, steps};
    }
    std::size_t size() const
    {
        return count;
    }

    std::size_t count;
    std::atomic<std::size_t>* steps;
};

///////////////////////////////////////////////////////////////////////////////
// The placement modes say which indices each share gets, neighboring ones
// (depth-first, the default) or every n-th one of n shares (breadth-first),
// and whether it starts with the last one. is_static: each share runs its own
// indices only.
template <typename Executor>
void test_placement_modes(Executor const& exec, bool const is_static)
{
    using hpx::threads::thread_placement_hint;
    namespace ex = hpx::execution::experimental;

    for (auto const mode :
        {thread_placement_hint::none, thread_placement_hint::depth_first,
            thread_placement_hint::breadth_first,
            thread_placement_hint::depth_first_reverse,
            thread_placement_hint::breadth_first_reverse})
    {
        bool const reverse =
            mode == thread_placement_hint::depth_first_reverse ||
            mode == thread_placement_hint::breadth_first_reverse;
        bool const breadth_first =
            mode == thread_placement_hint::breadth_first ||
            mode == thread_placement_hint::breadth_first_reverse;

        hpx::threads::thread_schedule_hint hint;
        hint.placement_mode(mode);
        auto const hinted = ex::with_hint(exec, hint);
        std::size_t const cores = ex::processing_units_count(hinted);

        for (std::size_t const size : {std::size_t(1), std::size_t(2), cores,
                 cores + 1, std::size_t(1000), std::size_t(1003)})
        {
            std::vector<std::size_t> indices(size);
            std::iota(indices.begin(), indices.end(), std::size_t(0));

            // on one core all indices are those of one share
            std::vector<std::size_t> order;
            hpx::parallel::execution::bulk_sync_execute(
                ex::with_processing_units_count(hinted, 1),
                [&](std::size_t const i) { order.push_back(i); }, indices);
            HPX_TEST_EQ(order.size(), size);
            HPX_TEST(reverse ? std::equal(order.begin(), order.end(),
                                   indices.rbegin(), indices.rend()) :
                               order == indices);

            // on all cores each index runs once, its result is in its place
            std::vector<std::atomic<int>> calls(size);
            std::vector<std::vector<std::size_t>> run_by(
                hpx::get_num_worker_threads());
            auto const results = hpx::parallel::execution::bulk_sync_execute(
                hinted,
                [&](std::size_t const i) {
                    ++calls[i];
                    run_by[hpx::get_worker_thread_num()].push_back(i);
                    return i;
                },
                indices);
            HPX_TEST(results == indices);
            HPX_TEST(std::all_of(calls.begin(), calls.end(),
                [](std::atomic<int> const& n) { return n.load() == 1; }));

            // bool results of neighboring indices, from different threads
            auto const is_third = [](std::size_t const i) {
                return i % 3 == 0;
            };
            std::vector<bool> const flags =
                hpx::parallel::execution::bulk_sync_execute(
                    hinted, is_third, indices);
            HPX_TEST_EQ(flags.size(), size);
            HPX_TEST(std::equal(indices.begin(), indices.end(), flags.begin(),
                flags.end(), [&](std::size_t const i, bool const flag) {
                    return is_third(i) == flag;
                }));

            // the number of steps through a shape is linear in its size
            std::atomic<std::size_t> steps{0};
            auto const from_steps = hpx::parallel::execution::bulk_sync_execute(
                hinted, [](std::size_t const i) { return i; },
                counting_steps_shape{size, &steps});
            HPX_TEST(from_steps == indices);
            HPX_TEST_LTE(steps.load(), 3 * size);

            // each index also runs once if each one has a task of its own
            hpx::threads::thread_schedule_hint independent = hint;
            independent.sharing_mode(
                hpx::threads::thread_sharing_hint::do_not_combine_tasks);
            std::vector<std::atomic<int>> independent_calls(size);
            hpx::parallel::execution::bulk_sync_execute(
                ex::with_hint(exec, independent),
                [&](std::size_t const i) { ++independent_calls[i]; }, indices);
            HPX_TEST(
                std::all_of(independent_calls.begin(), independent_calls.end(),
                    [](std::atomic<int> const& n) { return n.load() == 1; }));

            // the indices of each share, in the order they ran in
            if (!is_static)
            {
                continue;
            }

            // The breadth-first modes deal the indices out in turn if all
            // shares run on one NUMA node, otherwise they are depth-first.
            auto const numa_node = [](std::size_t const worker) {
                return hpx::threads::get_topology().get_numa_node_number(
                    hpx::resource::get_partitioner().get_pu_num(worker));
            };
            std::vector<std::size_t> nodes;
            for (std::size_t w = 0; w != run_by.size(); ++w)
            {
                if (!run_by[w].empty())
                {
                    nodes.push_back(numa_node(w));
                }
            }
            std::size_t const shares = (std::min) (cores, size);
            HPX_TEST_EQ(nodes.size(), shares);
            bool const one_node = std::adjacent_find(nodes.begin(), nodes.end(),
                                      std::not_equal_to<>()) == nodes.end();
            std::size_t const step = breadth_first && one_node ? shares : 1;
            for (std::vector<std::size_t>& run : run_by)
            {
                if (reverse)
                {
                    std::reverse(run.begin(), run.end());
                }
                HPX_TEST(std::adjacent_find(run.begin(), run.end(),
                             [step](std::size_t a, std::size_t b) {
                                 return b != a + step;
                             }) == run.end());
                if (step != 1 && !run.empty())
                {
                    HPX_TEST_LT(run.front(), shares);
                }
            }
        }
    }
}

///////////////////////////////////////////////////////////////////////////////
// A shape that can be read only once: on one core its elements are read in
// their order, one before each call, whatever the placement mode is.
template <typename Iter>
struct stream_shape
{
    using iterator = Iter;
    using const_iterator = Iter;
    using value_type = typename std::iterator_traits<Iter>::value_type;

    iterator begin() const
    {
        return iterator(*stream);
    }
    iterator end() const
    {
        return {};
    }
    std::size_t size() const
    {
        return count;
    }

    std::istream* stream;
    std::size_t count;
};

template <typename Executor>
void test_single_pass_shapes(Executor const& exec)
{
    using hpx::threads::thread_placement_hint;
    namespace ex = hpx::execution::experimental;

    for (auto const mode : {thread_placement_hint::none,
             thread_placement_hint::breadth_first_reverse})
    {
        hpx::threads::thread_schedule_hint hint;
        hint.placement_mode(mode);
        auto const one_core =
            ex::with_processing_units_count(ex::with_hint(exec, hint), 1);

        std::istringstream numbers("10 20 30 40 50");
        std::vector<int> const values =
            hpx::parallel::execution::bulk_sync_execute(
                one_core, [](int const i) { return i; },
                stream_shape<std::istream_iterator<int>>{&numbers, 5});
        HPX_TEST(values == std::vector<int>({10, 20, 30, 40, 50}));

        std::istringstream text("abc");
        std::vector<char> const characters =
            hpx::parallel::execution::bulk_sync_execute(
                one_core, [](char const c) { return c; },
                stream_shape<std::istreambuf_iterator<char>>{&text, 3});
        HPX_TEST(characters == std::vector<char>({'a', 'b', 'c'}));

        // the elements after the one whose call throws are not read
        std::istringstream rest("1 2 3");
        HPX_TEST_THROW(hpx::parallel::execution::bulk_sync_execute(
                           one_core, [](int) { throw std::runtime_error(""); },
                           stream_shape<std::istream_iterator<int>>{&rest, 3}),
            std::runtime_error);
        int next = 0;
        rest >> next;
        HPX_TEST_EQ(next, 2);
    }
}

///////////////////////////////////////////////////////////////////////////////
void test_get_scheduler()
{
    namespace ex = hpx::execution::experimental;
    namespace tt = hpx::this_thread::experimental;

    std::cerr << "test_get_scheduler\n";

    // Test 1: get_scheduler returns a valid scheduler
    suspending_fork_join_executor exec{};
    auto sched = ex::get_scheduler(exec);

    // Test 2: scheduler can be used to schedule work via then + sync_wait
    auto result = hpx::get<0>(
        *(tt::sync_wait(ex::then(ex::schedule(sched), []() { return 42; }))));
    HPX_TEST_EQ(result, 42);

    // Test 3: scheduled work runs on an HPX worker thread
    hpx::thread::id scheduled_thread_id{};
    tt::sync_wait(ex::then(ex::schedule(sched),
        [&]() { scheduled_thread_id = hpx::this_thread::get_id(); }));
    HPX_TEST(scheduled_thread_id != hpx::thread::id{});
}

///////////////////////////////////////////////////////////////////////////////
// The executor is constexpr default constructible, its worker threads are
// created on first use.
static_assert(
    std::is_nothrow_default_constructible_v<suspending_fork_join_executor>);

constinit suspending_fork_join_executor global_exec{};

void test_lazy_initialization()
{
    std::cerr << "test_lazy_initialization\n";

    // queries work before the worker threads exist
    std::size_t const pu_count =
        hpx::execution::experimental::processing_units_count(global_exec);
    HPX_TEST_EQ(pu_count, hpx::get_num_worker_threads());

    count1 = 0;
    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    hpx::parallel::execution::bulk_sync_execute(global_exec, &bulk_test, v, 42);
    HPX_TEST_EQ(count1.load(), n);
    HPX_TEST_EQ(
        hpx::execution::experimental::processing_units_count(global_exec),
        pu_count);

    // copies share the worker threads
    suspending_fork_join_executor const copy = global_exec;
    HPX_TEST(copy == global_exec);
    hpx::parallel::execution::bulk_sync_execute(copy, &bulk_test, v, 42);
    HPX_TEST_EQ(count1.load(), 2 * n);

    // an executor that is copied into an execution policy before its first
    // use creates its worker threads when it is copied
    suspending_fork_join_executor fresh{};
    hpx::for_each(hpx::execution::par.on(fresh), v.begin(), v.end(),
        [](int) { ++count1; });
    HPX_TEST_EQ(count1.load(), 3 * n);

    // release the worker threads of the global executor while the runtime
    // is still running
    global_exec = suspending_fork_join_executor{};
}

// Threads that copy an executor at the same time, before its first use, all
// create its worker threads (the first one publishes them, see data()). All
// copies work afterwards.
void test_concurrent_copies()
{
    std::cerr << "test_concurrent_copies\n";

    for (int round = 0; round != 10; ++round)
    {
        suspending_fork_join_executor const exec{};

        constexpr std::size_t num_copies = 16;
        hpx::latch start(num_copies + 1);
        std::vector<hpx::future<suspending_fork_join_executor>> copies;
        copies.reserve(num_copies);
        for (std::size_t i = 0; i != num_copies; ++i)
        {
            copies.push_back(hpx::async([&] {
                start.arrive_and_wait();
                return suspending_fork_join_executor(exec);
            }));
        }
        start.arrive_and_wait();

        count1 = 0;
        constexpr std::size_t n = 107;
        std::vector<int> v(n);
        for (auto& f : copies)
        {
            hpx::parallel::execution::bulk_sync_execute(
                f.get(), &bulk_test, v, 42);
        }
        hpx::parallel::execution::bulk_sync_execute(exec, &bulk_test, v, 42);
        HPX_TEST_EQ(count1.load(), (num_copies + 1) * n);
    }
}

///////////////////////////////////////////////////////////////////////////////
hpx::threads::mask_type mask_of_workers(
    std::size_t const first, std::size_t const last, std::size_t const skip)
{
    auto const& rp = hpx::resource::get_partitioner();

    hpx::threads::mask_type mask = hpx::threads::mask_type();
    hpx::threads::resize(mask, hpx::threads::hardware_concurrency());
    for (std::size_t i = first; i != last; ++i)
    {
        if (i != skip)
        {
            hpx::threads::set(mask, rp.get_pu_num(i));
        }
    }
    return mask;
}

// Run regions and check that they don't run anything on the calling thread.
void check_caller_not_participating(suspending_fork_join_executor const& exec,
    std::size_t const expected_pu_count)
{
    HPX_TEST_EQ(hpx::execution::experimental::processing_units_count(exec),
        expected_pu_count);

    auto const caller = hpx::this_thread::get_id();
    std::atomic<std::size_t> on_caller{0};
    std::atomic<std::size_t> count{0};

    constexpr std::size_t n = 107;
    std::vector<int> v(n);
    for (int i = 0; i != 10; ++i)
    {
        hpx::parallel::execution::bulk_sync_execute(
            exec,
            [&](int) {
                ++count;
                if (hpx::this_thread::get_id() == caller)
                    ++on_caller;
            },
            v);
    }
    HPX_TEST_EQ(count.load(), 10 * n);
    HPX_TEST_EQ(on_caller.load(), static_cast<std::size_t>(0));
}

// The PU of the calling thread is not in the executor's PU mask.
void test_caller_not_in_mask(
    suspending_fork_join_executor::loop_schedule const schedule)
{
    std::cerr << "test_caller_not_in_mask: " << schedule << "\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    if (num_threads < 2)
        return;

    suspending_fork_join_executor const exec(
        mask_of_workers(0, num_threads, hpx::get_worker_thread_num()),
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::small_, schedule);

    check_caller_not_participating(exec, num_threads - 1);
}

// The calling thread runs on a worker thread whose number is not smaller
// than the number of PUs of the executor (see #8230).
void test_caller_on_higher_worker(
    suspending_fork_join_executor::loop_schedule const schedule)
{
    std::cerr << "test_caller_on_higher_worker: " << schedule << "\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    if (num_threads < 3)
        return;

    std::size_t const caller_worker = num_threads - 1;
    hpx::execution::parallel_executor const pexec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(
            static_cast<std::int16_t>(caller_worker)));

    hpx::async(pexec, [&] {
        HPX_TEST_EQ(hpx::get_worker_thread_num(), caller_worker);

        suspending_fork_join_executor const exec(
            mask_of_workers(0, 2, static_cast<std::size_t>(-1)),
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::small_, schedule);

        check_caller_not_participating(exec, 2);
    }).get();
}

// The calling thread is not an HPX thread.
void test_external_caller(
    suspending_fork_join_executor::loop_schedule const schedule)
{
    std::cerr << "test_external_caller: " << schedule << "\n";

    std::atomic<bool> done{false};
    std::atomic<std::size_t> count{0};
    constexpr std::size_t n = 107;

    std::thread t([&] {
        {
            suspending_fork_join_executor const exec(
                hpx::threads::thread_priority::bound,
                hpx::threads::thread_stacksize::small_, schedule);

            std::vector<int> v(n);
            for (int i = 0; i != 10; ++i)
            {
                hpx::parallel::execution::bulk_sync_execute(
                    exec, [&](int) { ++count; }, v);
            }

            // empty regions do nothing, with any placement mode
            for (auto const mode :
                {hpx::threads::thread_placement_hint::none,
                    hpx::threads::thread_placement_hint::breadth_first,
                    hpx::threads::thread_placement_hint::breadth_first_reverse})
            {
                hpx::threads::thread_schedule_hint hint;
                hint.placement_mode(mode);
                hpx::parallel::execution::bulk_sync_execute(
                    hpx::execution::experimental::with_hint(exec, hint),
                    [&](int) { ++count; }, std::vector<int>{});
            }
        }

        // the executor waits in its destructor for its worker threads
        done = true;
    });

    // The core of this thread has a worker thread of the executor as well,
    // so this thread must not block it.
    while (!done)
    {
        hpx::this_thread::yield();
    }
    t.join();

    HPX_TEST_EQ(count.load(), 10 * n);
}

///////////////////////////////////////////////////////////////////////////////
void test_nested_use()
{
    std::cerr << "test_nested_use\n";

    if (hpx::get_num_worker_threads() < 2)
    {
        return;    // the regions run on the calling thread
    }

    suspending_fork_join_executor const exec;
    std::atomic<std::size_t> caught{0};

    constexpr std::size_t n = 16;
    std::vector<int> v(n);
    hpx::parallel::execution::bulk_sync_execute(
        exec,
        [&](int) {
            try
            {
                hpx::parallel::execution::bulk_sync_execute(
                    exec, [](int) {}, std::vector<int>(4));
            }
            catch (hpx::exception const& e)
            {
                if (e.get_error() == hpx::error::bad_request)
                    ++caught;
            }
        },
        v);
    HPX_TEST_EQ(caught.load(), n);

    // the executor can still be used
    count1 = 0;
    hpx::parallel::execution::bulk_sync_execute(exec, &bulk_test, v, 42);
    HPX_TEST_EQ(count1.load(), n);
}

// A region on the slots [first, first + count) of exec whose index 0 waits
// until release is set (at most 10 seconds), started from a new thread.
// Returns once index 0 runs; the future holds whether index 0 saw release
// set (false if it timed out). Throws if the region ended before index 0
// ran.
hpx::future<bool> hold_slots(suspending_fork_join_executor const& exec,
    std::size_t const first, std::size_t const count,
    std::atomic<bool>& release)
{
    auto const e = hpx::execution::experimental::with_first_core(
        hpx::execution::experimental::with_processing_units_count(exec, count),
        first);

    auto started = std::make_shared<std::atomic<bool>>(false);
    hpx::future<bool> f = hpx::async([e, started, &release] {
        bool released = false;
        hpx::parallel::execution::bulk_sync_execute(
            e,
            [&](int const i) {
                if (i != 0)
                    return;
                *started = true;
                auto const end =
                    std::chrono::steady_clock::now() + std::chrono::seconds(10);
                while (
                    !release.load() && std::chrono::steady_clock::now() < end)
                {
                    hpx::this_thread::yield();
                }
                released = release.load();
            },
            std::vector<int>(16));
        return released;
    });
    while (!started->load() && !f.is_ready())
    {
        hpx::this_thread::yield();
    }
    if (!started->load())
    {
        // the region ended (or threw) before index 0 ran
        f.get();
        HPX_THROW_EXCEPTION(hpx::error::assertion_failure, "hold_slots",
            "the holding region ended before it held its slots");
    }
    return f;
}

// Regions on different slots run at the same time. (A region on one core
// runs on the calling thread, it takes no slots.)
void test_concurrent_regions(
    suspending_fork_join_executor::loop_schedule const schedule)
{
    std::cerr << "test_concurrent_regions: " << schedule << "\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    if (num_threads < 4)
        return;

    suspending_fork_join_executor const exec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::small_, schedule);

    std::atomic<bool> release{false};
    hpx::future<bool> held = hold_slots(exec, 0, 2, release);

    // the other slots run a region meanwhile
    auto const others = hpx::execution::experimental::with_first_core(
        hpx::execution::experimental::with_processing_units_count(
            exec, num_threads - 2),
        2);
    for (int r = 0; r != 10; ++r)
    {
        count1 = 0;
        hpx::parallel::execution::bulk_sync_execute(
            others, &bulk_test, std::vector<int>(107), 42);
        HPX_TEST_EQ(count1.load(), std::size_t(107));
    }
    HPX_TEST(!release.load());

    release = true;
    HPX_TEST(held.get());
}

// A region on slots that run another region throws.
void test_overlapping_regions()
{
    std::cerr << "test_overlapping_regions\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    if (num_threads < 3)
        return;

    suspending_fork_join_executor const exec;

    std::atomic<bool> release{false};
    hpx::future<bool> held = hold_slots(exec, 1, 2, release);

    bool caught = false;
    try
    {
        auto const e = hpx::execution::experimental::with_first_core(
            hpx::execution::experimental::with_processing_units_count(exec, 2),
            0);
        hpx::parallel::execution::bulk_sync_execute(
            e, [](int) {}, std::vector<int>(16));
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::bad_request;
    }
    HPX_TEST(caught);

    release = true;
    HPX_TEST(held.get());

    // the slots were released again
    count1 = 0;
    std::vector<int> v(107);
    hpx::parallel::execution::bulk_sync_execute(exec, &bulk_test, v, 42);
    HPX_TEST_EQ(count1.load(), v.size());
}

// A first core given as the largest std::size_t is a slot like any other
// (wrapping around), not the placement at the calling thread: the region
// runs on that slot and the next, whichever worker it is called from.
void test_largest_first_core()
{
    std::cerr << "test_largest_first_core\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    if (num_threads < 2)
        return;

    suspending_fork_join_executor const exec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::small_,
        suspending_fork_join_executor::loop_schedule::static_);
    std::size_t const largest = (std::numeric_limits<std::size_t>::max)();
    auto const e = hpx::execution::experimental::with_first_core(
        hpx::execution::experimental::with_processing_units_count(exec, 2),
        largest);
    std::size_t const first = largest % num_threads;
    std::size_t const second = (first + 1) % num_threads;

    for (std::size_t caller = 0; caller != num_threads; ++caller)
    {
        hpx::execution::parallel_executor const pexec(
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(
                static_cast<std::int16_t>(caller)));
        std::vector<std::size_t> const workers = hpx::async(pexec, [&] {
            std::vector<std::atomic<bool>> ran(num_threads);
            hpx::parallel::execution::bulk_sync_execute(
                e, [&](int) { ran[hpx::get_worker_thread_num()] = true; },
                std::vector<int>(16));
            std::vector<std::size_t> result;
            for (std::size_t w = 0; w != num_threads; ++w)
            {
                if (ran[w])
                    result.push_back(w);
            }
            return result;
        }).get();
        HPX_TEST(!workers.empty());
        for (std::size_t const w : workers)
        {
            HPX_TEST_MSG(w == first || w == second,
                "a region of the largest first core ran elsewhere");
        }
    }
}

void test_nostack_rejected()
{
    std::cerr << "test_nostack_rejected\n";

    if (hpx::get_num_worker_threads() < 2)
    {
        return;    // the executor creates no threads
    }

    suspending_fork_join_executor const exec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::nostack);

    bool caught = false;
    try
    {
        hpx::parallel::execution::bulk_sync_execute(
            exec, [](int) {}, std::vector<int>(4));
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::bad_parameter;
    }
    HPX_TEST(caught);
}

// Work bound to each of the cores runs while the executor is idle.
void test_idle_cores_run_other_work()
{
    std::cerr << "test_idle_cores_run_other_work\n";

    suspending_fork_join_executor const exec;
    std::vector<int> v(64);
    hpx::parallel::execution::bulk_sync_execute(exec, [](int) {}, v);

    std::size_t const num_threads = hpx::get_num_worker_threads();
    std::vector<hpx::future<std::size_t>> futures;
    futures.reserve(num_threads);
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        hpx::execution::parallel_executor const pexec(
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::default_,
            hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(i)));
        futures.push_back(
            hpx::async(pexec, [] { return hpx::get_worker_thread_num(); }));
    }
    for (std::size_t i = 0; i != num_threads; ++i)
    {
        HPX_TEST_EQ(futures[i].get(), i);
    }

    // and the executor still works afterwards
    count1 = 0;
    hpx::parallel::execution::bulk_sync_execute(exec, &bulk_test, v, 42);
    HPX_TEST_EQ(count1.load(), v.size());
}

// With dynamic scheduling a region is done once its indices are: it doesn't
// wait for a worker thread that can't run yet, and that worker thread skips
// the region once it runs.
// Many tiny regions with dynamic scheduling: the calling thread does all of
// the work before most worker threads join, so they find the region done
// (and must neither offer it on nor touch it after it ended).
void test_tiny_dynamic_regions()
{
    std::cerr << "test_tiny_dynamic_regions\n";

    if (hpx::get_num_worker_threads() < 2)
    {
        return;
    }

    for (auto const spin :
        {std::chrono::nanoseconds(1000000), std::chrono::nanoseconds(0)})
    {
        suspending_fork_join_executor const exec(
            hpx::threads::thread_priority::bound,
            hpx::threads::thread_stacksize::small_,
            suspending_fork_join_executor::loop_schedule::dynamic, spin);

        for (int r = 0; r != 20000; ++r)
        {
            std::vector<int> v(1 + r % 8);
            count1 = 0;
            hpx::parallel::execution::bulk_sync_execute(
                exec, &bulk_test, v, 42);
            HPX_TEST_EQ(count1.load(), v.size());
        }
    }
}

void test_late_worker()
{
    std::cerr << "test_late_worker\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    std::size_t const caller = hpx::get_worker_thread_num();
    if (num_threads < 2 || caller == static_cast<std::size_t>(-1))
    {
        return;
    }

    // the worker threads suspend right after a region
    suspending_fork_join_executor const exec(
        hpx::threads::thread_priority::normal,
        hpx::threads::thread_stacksize::small_,
        suspending_fork_join_executor::loop_schedule::dynamic,
        std::chrono::nanoseconds(0));

    std::vector<int> v(1000);
    auto const run_region = [&] {
        count1 = 0;
        hpx::parallel::execution::bulk_sync_execute(exec, &bulk_test, v, 42);
        HPX_TEST_EQ(count1.load(), v.size());
    };
    run_region();
    hpx::this_thread::sleep_for(std::chrono::milliseconds(10));

    // keep the core of another worker thread busy: the executor's worker
    // thread on it can't run until this ends
    std::size_t const blocked = caller == num_threads - 1 ? 0 : num_threads - 1;
    std::atomic<bool> started = false;
    std::atomic<bool> release = false;
    hpx::execution::parallel_executor const pexec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(blocked)));
    hpx::future<void> blocker = hpx::async(pexec, [&] {
        started = true;
        auto const end =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!release.load() && std::chrono::steady_clock::now() < end)
        {
        }
    });
    while (!started.load())
    {
        hpx::this_thread::yield();
    }

    // the region ends without the blocked worker thread
    auto const start = std::chrono::steady_clock::now();
    run_region();
    HPX_TEST(
        std::chrono::steady_clock::now() - start < std::chrono::seconds(2));
    run_region();

    // and once it runs again, it skips the regions it was woken for
    release = true;
    blocker.get();
    run_region();
}

// Regions on slots in both words of the executor's free slots (64 slots each)
// run next to each other, and a region on held slots throws, wherever the
// held slots are.
void test_regions_across_slot_words(
    suspending_fork_join_executor::loop_schedule const schedule)
{
    std::cerr << "test_regions_across_slot_words: " << schedule << "\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    if (num_threads < 66)
        return;

    suspending_fork_join_executor const exec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::small_, schedule);

    auto const on_slots = [&](std::size_t const first,
                              std::size_t const count) {
        return hpx::execution::experimental::with_first_core(
            hpx::execution::experimental::with_processing_units_count(
                exec, count),
            first);
    };
    auto const run_region = [&](std::size_t const first,
                                std::size_t const count) {
        count1 = 0;
        hpx::parallel::execution::bulk_sync_execute(
            on_slots(first, count), &bulk_test, std::vector<int>(1000), 42);
        HPX_TEST_EQ(count1.load(), std::size_t(1000));
    };

    // Holding slot 64 makes a claim of 63 and 64 fail after reaching
    // the second word. Slot 63 must be free for the next region.
    {
        std::atomic<bool> release{false};
        hpx::future<bool> held = hold_slots(exec, 64, 2, release);
        hpx::latch start(2);
        auto conflicting = hpx::async([&] {
            start.arrive_and_wait();
            try
            {
                hpx::parallel::execution::bulk_sync_execute(
                    on_slots(63, 2), [](int) {}, std::vector<int>(16));
            }
            catch (hpx::exception const& e)
            {
                return e.get_error() == hpx::error::bad_request;
            }
            return false;
        });
        start.arrive_and_wait();
        HPX_TEST_NO_THROW(run_region(62, 2));
        HPX_TEST(conflicting.get());
        HPX_TEST_NO_THROW(run_region(62, 2));
        release = true;
        HPX_TEST(held.get());
        run_region(63, 2);
    }

    if (num_threads <= 67)
        return;

    // slots 62 to 65 are held, two in each word
    std::atomic<bool> release{false};
    hpx::future<bool> held = hold_slots(exec, 62, 4, release);

    // the slots before them, after them, and all others (wrapping around)
    run_region(0, 62);
    run_region(66, num_threads - 66);
    run_region(66, num_threads - 4);

    // a region on some of them throws, and claims nothing
    for (std::size_t const first : {60, 63, 65})
    {
        bool caught = false;
        try
        {
            hpx::parallel::execution::bulk_sync_execute(
                on_slots(first, 4), [](int) {}, std::vector<int>(16));
        }
        catch (hpx::exception const& e)
        {
            caught = e.get_error() == hpx::error::bad_request;
        }
        HPX_TEST(caught);
        run_region(0, 62);
        run_region(66, num_threads - 66);
    }
    HPX_TEST(!release.load());

    release = true;
    HPX_TEST(held.get());

    // all slots are free again
    run_region(60, 8);
    run_region(0, num_threads);
}

// A worker thread of the executor that spins for the next region gives way
// to a thread that waits on its core: that thread starts long before the
// spin ends.
void test_spinning_worker_gives_way()
{
    std::cerr << "test_spinning_worker_gives_way\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    std::size_t const caller = hpx::get_worker_thread_num();
    if (num_threads < 2 || caller == static_cast<std::size_t>(-1))
    {
        return;
    }

    // the worker threads spin for a minute after a region
    suspending_fork_join_executor const exec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::small_,
        suspending_fork_join_executor::loop_schedule::static_,
        std::chrono::seconds(60));

    std::vector<int> v(num_threads);
    hpx::parallel::execution::bulk_sync_execute(exec, [](int) {}, v);

    // a thread bound to the core of another worker thread
    std::size_t const other = (caller + 1) % num_threads;
    std::atomic<bool> started = false;
    hpx::execution::parallel_executor const pexec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(other)));
    auto const start = std::chrono::steady_clock::now();
    hpx::future<void> f = hpx::async(pexec, [&] { started = true; });
    while (!started.load() &&
        std::chrono::steady_clock::now() - start < std::chrono::seconds(10))
    {
        hpx::this_thread::yield();
    }
    HPX_TEST(started.load());
    f.get();

    // and the executor still works afterwards
    count1 = 0;
    hpx::parallel::execution::bulk_sync_execute(exec, &bulk_test, v, 42);
    HPX_TEST_EQ(count1.load(), v.size());
}

// The calling thread that spins at the end of a region gives way to a thread
// that waits on its core as well: that thread starts while the worker
// threads still run their shares.
void test_spinning_caller_gives_way()
{
    std::cerr << "test_spinning_caller_gives_way\n";

    std::size_t const num_threads = hpx::get_num_worker_threads();
    std::size_t const caller = hpx::get_worker_thread_num();
    if (num_threads < 2 || caller == static_cast<std::size_t>(-1))
    {
        return;
    }

    // the calling thread spins for a minute at the end of a region
    suspending_fork_join_executor const exec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::small_,
        suspending_fork_join_executor::loop_schedule::static_,
        std::chrono::seconds(60));

    // The shares on the worker threads wait for the thread posted to the
    // core of the calling thread (for at most 10 seconds), one of them posts
    // it. The share of the calling thread ends at once.
    std::atomic<bool> posted = false;
    std::atomic<bool> started = false;
    hpx::future<void> task;    // set by the share that posts it
    hpx::execution::parallel_executor const pexec(
        hpx::threads::thread_priority::bound,
        hpx::threads::thread_stacksize::default_,
        hpx::threads::thread_schedule_hint(static_cast<std::int16_t>(caller)));
    std::vector<int> v(num_threads);
    hpx::parallel::execution::bulk_sync_execute(
        exec,
        [&](int) {
            if (hpx::get_worker_thread_num() == caller)
            {
                return;
            }
            auto const start = std::chrono::steady_clock::now();
            if (!posted.exchange(true))
            {
                // let the calling thread reach its spin first
                while (std::chrono::steady_clock::now() - start <
                    std::chrono::milliseconds(10))
                {
                }
                task = hpx::async(pexec, [&] { started = true; });
            }
            while (!started.load() &&
                std::chrono::steady_clock::now() - start <
                    std::chrono::seconds(10))
            {
            }
        },
        v);
    HPX_TEST(started.load());

    // the posted thread uses started: wait for it before it goes out of
    // scope (after the check, which would else always pass)
    HPX_TEST(task.valid());
    if (task.valid())
    {
        task.get();
    }

    // and the executor still works afterwards
    count1 = 0;
    hpx::parallel::execution::bulk_sync_execute(exec, &bulk_test, v, 42);
    HPX_TEST_EQ(count1.load(), v.size());
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    static_check_executor();

    test_lazy_initialization();
    test_concurrent_copies();

    // P2300 get_scheduler bridge test
    test_get_scheduler();
    test_sync_execute();
    test_async_execute();
    test_min_chunk_time();

    test_static_large_range();
    test_placement_modes(
        hpx::execution::experimental::shared_suspending_fork_join_executor(),
        false);

    for (auto const schedule : {
             suspending_fork_join_executor::loop_schedule::static_,
             suspending_fork_join_executor::loop_schedule::dynamic,
         })
    {
        test_caller_not_in_mask(schedule);
        test_caller_on_higher_worker(schedule);
        test_external_caller(schedule);
        test_concurrent_regions(schedule);
        test_regions_across_slot_words(schedule);

        test_single_pass_shapes(
            suspending_fork_join_executor(hpx::threads::thread_priority::bound,
                hpx::threads::thread_stacksize::small_, schedule));
        test_placement_modes(
            suspending_fork_join_executor(hpx::threads::thread_priority::bound,
                hpx::threads::thread_stacksize::small_, schedule),
            schedule == suspending_fork_join_executor::loop_schedule::static_);
    }

    test_nested_use();
    test_overlapping_regions();
    test_largest_first_core();
    test_nostack_rejected();
    test_idle_cores_run_other_work();
    test_late_worker();
    test_tiny_dynamic_regions();
    test_spinning_worker_gives_way();
    test_spinning_caller_gives_way();

    for (auto const priority : {
             hpx::threads::thread_priority::low,
             hpx::threads::thread_priority::normal,
             hpx::threads::thread_priority::high,
             hpx::threads::thread_priority::bound,
         })
    {
        for (auto const schedule : {
                 suspending_fork_join_executor::loop_schedule::static_,
                 suspending_fork_join_executor::loop_schedule::dynamic,
             })
        {
            // a spin duration of zero suspends on every wait
            for (auto const spin_duration : {
                     std::chrono::nanoseconds(0),
                     suspending_fork_join_executor::default_spin_duration,
                 })
            {
                test_executor(priority, hpx::threads::thread_stacksize::small_,
                    schedule, spin_duration);
            }
        }
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    // Initialize and run HPX
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
