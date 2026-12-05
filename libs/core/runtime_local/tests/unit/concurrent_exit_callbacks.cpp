//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A second caller of runtime::stopping() on another thread must not return
// before the first caller has finished running the exit callbacks.
//
// This calls stopping() and not stop(): hpx::local::stop() rejects a second
// caller before it reaches the runtime, and runtime::stop() does not serialize
// the service teardown which follows stopping(). The runtime is torn down once,
// by hpx::local::stop(), after both callers have been joined.

#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <thread>

namespace {

    std::promise<void> finalized;
    constexpr std::chrono::seconds deadline(20);

    // Time given to the second caller to return too early. A correct
    // implementation can't return during this time, however long it is.
    constexpr std::chrono::milliseconds grace_period(500);

    // On a timeout other threads may still be blocked inside the runtime, so
    // end the process without unwinding or destroying anything.
    void wait_or_exit(std::future<void> const& f, char const* what)
    {
        if (f.wait_for(deadline) != std::future_status::ready)
        {
            std::cerr << "timed out waiting for " << what << std::endl;
            std::_Exit(EXIT_FAILURE);
        }
    }
}    // namespace

int hpx_main()
{
    int const result = hpx::local::finalize();
    finalized.set_value();
    return result;
}

int main(int argc, char* argv[])
{
    std::future<void> const finalized_future = finalized.get_future();

    if (!hpx::local::start(hpx_main, argc, argv) ||
        hpx::get_runtime_ptr() == nullptr)
    {
        // also reached for --hpx:help and --hpx:version
        std::cerr << "the runtime was not started" << std::endl;
        return EXIT_FAILURE;
    }

    // don't change the runtime state while it is still finalizing
    wait_or_exit(finalized_future, "hpx::local::finalize");

    hpx::runtime& rt = hpx::get_runtime();

    std::promise<void> entered;
    std::promise<void> release;
    std::promise<void> calling;
    std::promise<void> first_returned;
    std::promise<void> second_returned;

    std::future<void> const entered_future = entered.get_future();
    std::future<void> const release_future = release.get_future();
    std::future<void> const calling_future = calling.get_future();
    std::future<void> const first_returned_future = first_returned.get_future();
    std::future<void> const second_returned_future =
        second_returned.get_future();

    std::atomic<bool> batch_done(false);

    HPX_TEST(hpx::register_on_exit([&] {
        entered.set_value();
        wait_or_exit(release_future, "the release of the exit callback");
    }));
    HPX_TEST(hpx::register_on_exit([&] { batch_done = true; }));

    std::thread first([&] {
        rt.stopping();
        first_returned.set_value();
    });
    wait_or_exit(entered_future, "the exit callback to start");

    bool second_saw_batch_done = false;
    std::thread second([&] {
        calling.set_value();
        rt.stopping();
        second_saw_batch_done = batch_done.load();
        second_returned.set_value();
    });
    wait_or_exit(calling_future, "the second caller to start");

    // This does not prove that the second caller has reached its wait, it only
    // gives it time to return if it does not wait.
    bool const returned_early = second_returned_future.wait_for(grace_period) ==
        std::future_status::ready;

    release.set_value();

    wait_or_exit(first_returned_future, "the first caller to return");
    wait_or_exit(second_returned_future, "the second caller to return");
    first.join();
    second.join();

    HPX_TEST(!returned_early);
    HPX_TEST(second_saw_batch_done);

    HPX_TEST_EQ(hpx::local::stop(), 0);

    return hpx::util::report_errors();
}
