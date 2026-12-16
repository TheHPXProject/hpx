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
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <cstddef>
#include <numeric>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
struct copy_failed
{
};

std::atomic<int> copies_left(0);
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
        if (--copies_left == 0)
        {
            throw copy_failed();
        }
    }
    function(function&&) noexcept {}

    function& operator=(function const&) = delete;
    function& operator=(function&&) = delete;

    Result operator()(int i) const
    {
        ++started;
        for (int n = 0; n != 10; ++n)
        {
            hpx::this_thread::yield();
        }
        ++finished;
        return static_cast<Result>(i);
    }
};

///////////////////////////////////////////////////////////////////////////////
// Let the first copy fail, then the second one, and so on, until the operation
// needs fewer copies than that.
template <typename Operation>
void test_failing_copies(int const size, Operation&& operation)
{
    int failures = 0;
    for (int n = 1; /**/; ++n)
    {
        started = 0;
        finished = 0;
        copies_left = n;

        bool failed = false;
        try
        {
            operation();
        }
        catch (copy_failed const&)
        {
            failed = true;
        }

        // none of the tasks is still running, or runs later
        int const num_finished = finished.load();
        HPX_TEST_EQ(started.load(), num_finished);

        if (!failed)
        {
            HPX_TEST_LT(0, copies_left.load());
            HPX_TEST_EQ(num_finished, size);
            break;
        }

        ++failures;
        HPX_TEST_LT(num_finished, size);

        for (int i = 0; i != 10; ++i)
        {
            hpx::this_thread::yield();
        }
        HPX_TEST_EQ(started.load(), num_finished);
    }

    // at least one copy for each task, except for one run directly
    HPX_TEST_LTE(size - 1, failures);
}

template <typename Executor>
void test_failed_launch(Executor const& exec, int const size)
{
    namespace ex = hpx::parallel::execution;

    std::vector<int> shape(size);
    std::iota(shape.begin(), shape.end(), 0);

    function<void> const f;
    test_failing_copies(size, [&] { ex::bulk_sync_execute(exec, f, shape); });
    test_failing_copies(
        size, [&] { ex::bulk_async_execute(exec, f, shape).get(); });

    function<int> const g;
    test_failing_copies(size, [&] { ex::bulk_sync_execute(exec, g, shape); });
    test_failing_copies(size, [&] {
        auto results = ex::bulk_async_execute(exec, g, shape);
        hpx::wait_all(results);
    });
}

int hpx_main()
{
    // 64 elements give parts larger than the hierarchical threshold of 7, their
    // tasks are launched by a task for each part. The tasks of the parts of 12
    // elements are launched by the calling thread.
    for (int const size : {64, 12})
    {
        test_failed_launch(
            hpx::execution::parallel_executor_spawn_hierarchically(), size);
        test_failed_launch(hpx::execution::to_hierarchical_spawning(
                               hpx::execution::parallel_policy_executor<
                                   hpx::launch::fork_policy>()),
            size);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
