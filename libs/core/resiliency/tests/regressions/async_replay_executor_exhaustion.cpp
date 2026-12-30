//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The versions of async_replay that take an executor used to throw an
// abort_replay_exception if the last allowed attempt was the one that succeeded.

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/resiliency.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace resiliency = hpx::resiliency::experimental;

std::atomic<std::size_t> attempts(0);

// throws for the given number of attempts, succeeds afterwards
int throwing_task(std::size_t failures)
{
    if (attempts++ < failures)
    {
        throw std::runtime_error("attempt failed");
    }
    return 42;
}

void throwing_void_task(std::size_t failures)
{
    throwing_task(failures);
}

// returns a wrong result for the given number of attempts
int wrong_result_task(std::size_t failures)
{
    return attempts++ < failures ? 0 : 42;
}

bool validate(int result)
{
    return result == 42;
}

template <typename F>
void test_succeeds(std::size_t expected_attempts, F&& f)
{
    attempts = 0;
    try
    {
        std::forward<F>(f)();
    }
    catch (resiliency::abort_replay_exception const&)
    {
        HPX_TEST_MSG(
            false, "abort_replay_exception after a successful attempt");
    }
    HPX_TEST_EQ(attempts.load(), expected_attempts);
}

int hpx_main()
{
    hpx::execution::parallel_executor exec;

    // n is the number of times a failed task is launched again, the task
    // succeeds with the last attempt
    for (std::size_t n : {0, 1, 5})
    {
        test_succeeds(n + 1, [&] {
            hpx::future<int> f =
                resiliency::async_replay(exec, n, &throwing_task, n);
            HPX_TEST_EQ(f.get(), 42);
        });

        test_succeeds(n + 1, [&] {
            hpx::future<void> f =
                resiliency::async_replay(exec, n, &throwing_void_task, n);
            f.get();
        });

        test_succeeds(n + 1, [&] {
            hpx::future<int> f = resiliency::async_replay_validate(
                exec, n, &validate, &wrong_result_task, n);
            HPX_TEST_EQ(f.get(), 42);
        });

        test_succeeds(n + 1, [&] {
            auto replay_exec = resiliency::make_replay_executor(exec, n);
            hpx::future<int> f = hpx::async(replay_exec, &throwing_task, n);
            HPX_TEST_EQ(f.get(), 42);
        });

        // one more failure than allowed still reports the error
        attempts = 0;
        hpx::future<int> f =
            resiliency::async_replay(exec, n, &throwing_task, n + 1);
        HPX_TEST_THROW(f.get(), std::runtime_error);
        HPX_TEST_EQ(attempts.load(), n + 1);

        attempts = 0;
        f = resiliency::async_replay_validate(
            exec, n, &validate, &wrong_result_task, n + 1);
        HPX_TEST_THROW(f.get(), resiliency::abort_replay_exception);
        HPX_TEST_EQ(attempts.load(), n + 1);
    }

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::local::init(hpx_main, argc, argv), 0);
    return hpx::util::report_errors();
}
