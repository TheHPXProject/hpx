//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Hierarchical bulk execution has to wait for the tasks it has launched if
// launching another one fails: they use objects on the stack of the launching
// thread, and the function may use objects of the caller.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <iterator>
#include <numeric>
#include <ranges>
#include <sstream>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
struct launch_failed
{
};

// the number of steps of an operation that can fail, up to the one that does
std::atomic<int> steps_left(0);

// temporary: print what ends the test, MSVC keeps the handler for each thread
void report_terminate()
{
    std::set_terminate([]() {
        std::cerr << "terminate called, exception: ";
        try
        {
            if (std::exception_ptr const e = std::current_exception())
            {
                std::rethrow_exception(e);
            }
            std::cerr << "none" << std::endl;
        }
        catch (launch_failed const&)
        {
            std::cerr << "launch_failed" << std::endl;
        }
        catch (std::exception const& e)
        {
            std::cerr << e.what() << std::endl;
        }
        catch (...)
        {
            std::cerr << "unknown" << std::endl;
        }
        std::abort();
    });
}

void take_step()
{
    if (--steps_left == 0)
    {
        report_terminate();
        std::cerr << "  throwing" << std::endl;
        throw launch_failed();
    }
}

int test_case = 0;

std::atomic<int> started(0);
std::atomic<int> finished(0);

// Launching a task copies the function: make one of the copies fail.
template <typename Result>
struct function
{
    function() = default;
    ~function() = default;

    function(function const&)
    {
        take_step();
    }
    function(function&&) noexcept {}

    function& operator=(function const&) = delete;
    function& operator=(function&&) = delete;

    Result operator()(int i) const
    {
        report_terminate();
        ++started;
        for (int n = 0; n != 10; ++n)
        {
            hpx::this_thread::yield();
        }
        ++finished;
        return static_cast<Result>(i);
    }
};

// A shape of the numbers below size: advancing its iterators can fail as well.
struct failing_shape
{
    struct iterator
    {
        using iterator_category = std::forward_iterator_tag;
        using value_type = int;
        using difference_type = std::ptrdiff_t;
        using pointer = int const*;
        using reference = int const&;

        reference operator*() const
        {
            return value;
        }
        iterator& operator++()
        {
            take_step();
            ++value;
            return *this;
        }
        iterator operator++(int)
        {
            iterator result(*this);
            ++*this;
            return result;
        }
        bool operator==(iterator const&) const = default;

        int value = 0;
    };

    iterator begin() const
    {
        return {0};
    }
    iterator end() const
    {
        return {count};
    }
    std::size_t size() const
    {
        return static_cast<std::size_t>(count);
    }

    int count = 0;
};

///////////////////////////////////////////////////////////////////////////////
// Let the first step fail, then the second one, and so on, until the operation
// needs fewer steps than that.
template <typename Operation>
void test_failing_steps(int const size, Operation&& operation)
{
    ++test_case;

    int failures = 0;
    for (int n = 1; /**/; ++n)
    {
        started = 0;
        finished = 0;
        steps_left = n;

        // shows where the test stopped if it crashes
        std::cerr << test_case << ", step " << n << std::endl;

        bool failed = false;
        try
        {
            operation();
        }
        catch (launch_failed const&)
        {
            failed = true;
        }
        std::cerr << (failed ? "  caught" : "  succeeded") << std::endl;

        // none of the tasks is still running, or runs later
        int const num_finished = finished.load();
        HPX_TEST_EQ(started.load(), num_finished);

        if (!failed)
        {
            HPX_TEST_LT(0, steps_left.load());
            HPX_TEST_EQ(num_finished, size);
            break;
        }

        ++failures;

        // all elements run if only advancing past the last one fails
        HPX_TEST_LTE(num_finished, size);

        for (int i = 0; i != 10; ++i)
        {
            hpx::this_thread::yield();
        }
        HPX_TEST_EQ(started.load(), num_finished);
    }

    // at least one copy for each task, except for one run directly
    HPX_TEST_LTE(size - 1, failures);
}

template <typename Executor, typename Shape>
void test_failed_launch(Executor const& exec, Shape const& shape)
{
    namespace ex = hpx::parallel::execution;

    int const size = static_cast<int>(shape.size());

    function<void> const f;
    test_failing_steps(size, [&] { ex::bulk_sync_execute(exec, f, shape); });
    test_failing_steps(
        size, [&] { ex::bulk_async_execute(exec, f, shape).get(); });

    function<int> const g;
    test_failing_steps(size, [&] { ex::bulk_sync_execute(exec, g, shape); });
    test_failing_steps(size, [&] {
        auto results = ex::bulk_async_execute(exec, g, shape);
        hpx::wait_all(results);
    });
}

// Deferred functions that were created before the failure must not run.
void test_failed_deferred_launch()
{
    namespace ex = hpx::parallel::execution;

    auto const exec = hpx::execution::to_hierarchical_spawning(
        hpx::execution::parallel_policy_executor<
            hpx::launch::deferred_policy>());

    std::vector<int> shape(64);
    std::iota(shape.begin(), shape.end(), 0);

    function<int> const f;
    bool failed = true;
    for (int n = 1; failed; ++n)
    {
        started = 0;
        steps_left = n;

        std::cerr << "deferred, step " << n << std::endl;

        failed = false;
        try
        {
            auto const results = ex::bulk_async_execute(exec, f, shape);
            HPX_TEST_EQ(results.size(), shape.size());
        }
        catch (launch_failed const&)
        {
            failed = true;
        }
        HPX_TEST_EQ(started.load(), 0);
    }
}

// The elements of a shape that can be read only once are all used if the
// calling thread launches their tasks.
void test_single_pass_shape()
{
    using iterator = std::istream_iterator<int>;

    hpx::execution::parallel_executor_spawn_hierarchically exec;
    exec.set_hierarchical_threshold(0);

    std::istringstream input("0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15");
    std::ranges::subrange<iterator, iterator,
        std::ranges::subrange_kind::sized> const shape(iterator(input),
        iterator(), 16);

    std::vector<int> const results =
        hpx::parallel::execution::bulk_sync_execute(
            exec, [](int i) { return i; }, shape);

    std::vector<int> expected(16);
    std::iota(expected.begin(), expected.end(), 0);
    HPX_TEST(results == expected);
}

// temporary: the steps of the crashing case that don't need an executor
template <typename F>
void capture_failing_copy(F&& f, std::vector<int> const& shape)
{
    std::size_t const begin = 0;
    auto it = shape.begin();
    auto spawn = [&, begin, f, it]() mutable { f(*it + int(begin)); };
    spawn();
}

template <typename F>
std::vector<hpx::future<int>> return_by_name(
    F&& f, std::vector<int> const& shape)
{
    std::vector<hpx::future<int>> results;
    results.resize(shape.size());

    std::exception_ptr exception;
    hpx::detail::try_catch_exception_ptr(
        [&]() { capture_failing_copy(f, shape); },
        [&](std::exception_ptr ep) { exception = std::move(ep); });
    std::cerr << "  stored" << std::endl;

    if (exception)
    {
        std::rethrow_exception(std::move(exception));
    }
    return results;
}

void test_without_executor()
{
    std::vector<int> const shape(64);
    function<int> const f;

    auto const run = [](char const* name, auto&& operation) {
        std::cerr << name << std::endl;
        steps_left = 1;
        bool failed = false;
        try
        {
            operation();
        }
        catch (launch_failed const&)
        {
            failed = true;
        }
        std::cerr << (failed ? "  caught" : "  succeeded") << std::endl;
        HPX_TEST(failed);
    };

    run("failing capture", [&] { capture_failing_copy(f, shape); });
    run("failing capture, results returned by name",
        [&] { return_by_name(f, shape); });
    run("failing capture, results unwrapped",
        [&] { hpx::unwrap(return_by_name(f, shape)); });
}

int hpx_main()
{
    report_terminate();
    test_without_executor();

    // 64 elements give parts larger than the hierarchical threshold of 7, their
    // tasks are launched by a task for each part. The tasks of the parts of 12
    // elements are launched by the calling thread.
    for (int const size : {64, 12})
    {
        std::vector<int> shape(size);
        std::iota(shape.begin(), shape.end(), 0);

        hpx::execution::parallel_executor_spawn_hierarchically const exec;
        test_failed_launch(exec, shape);
        test_failed_launch(exec, failing_shape{size});

        auto const fork_exec = hpx::execution::to_hierarchical_spawning(
            hpx::execution::parallel_policy_executor<
                hpx::launch::fork_policy>());
        test_failed_launch(fork_exec, shape);
        test_failed_launch(fork_exec, failing_shape{size});
    }

    test_failed_deferred_launch();
    test_single_pass_shape();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    report_terminate();

    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
