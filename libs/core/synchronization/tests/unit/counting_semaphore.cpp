//  Copyright (c) 2011-2012 Bryce Adelstein-Lelbach
//  Copyright (c) 2015 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/execution.hpp>
#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/semaphore.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
std::atomic<int> count(0);

void worker(hpx::counting_semaphore_var<>& sem)
{
    ++count;
    sem.signal();    // signal main thread
}

///////////////////////////////////////////////////////////////////////////////
// A waiter that needs more credits than are available must not prevent a
// waiter queued behind it from proceeding (see #8457).
//
// The sleep_for calls make it very likely that the wait(2) waiter is queued
// before the second waiter, but they don't guarantee it. If the order ends up
// reversed, the test still passes without exercising the problem. There is no
// good way to observe the queue order from the outside.
template <typename SecondWaiter>
void test_mixed_wait_counts(SecondWaiter second_waiter)
{
    hpx::counting_semaphore_var<> sem(0);

    // the first waiter needs two credits and is queued first
    auto first = hpx::async([&] { sem.wait(2); });
    hpx::this_thread::sleep_for(std::chrono::milliseconds(100));

    // the second waiter needs only one credit
    auto second = hpx::async([&] { return second_waiter(sem); });
    hpx::this_thread::sleep_for(std::chrono::milliseconds(100));

    // one credit is enough for the second waiter, but not for the first one
    sem.signal(1);
    HPX_TEST(
        second.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready);
    HPX_TEST(first.wait_for(std::chrono::milliseconds(100)) ==
        hpx::future_status::timeout);

    // two more credits release the first waiter
    sem.signal(2);
    HPX_TEST(
        first.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready);

    first.get();
    HPX_TEST(second.get());
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    hpx::counting_semaphore_var<> sem;

    for (std::size_t i = 0; i != 10; ++i)
        hpx::post(&worker, std::ref(sem));

    // Wait for all threads to finish executing.
    sem.wait(10);

    HPX_TEST_EQ(count, 10);

    test_mixed_wait_counts([](hpx::counting_semaphore_var<>& sem) {
        sem.wait(1);
        return true;
    });

    // same with a timed waiter, this goes through wait_until()
    test_mixed_wait_counts([](hpx::counting_semaphore_var<>& sem) {
        return sem.try_acquire_for(std::chrono::seconds(20));
    });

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
