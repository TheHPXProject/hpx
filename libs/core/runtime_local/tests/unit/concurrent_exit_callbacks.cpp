//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A second caller of runtime::stopping() must not return before the first
// caller has finished running the exit callbacks. The first caller is a native
// thread, the second one an HPX thread.
//
// Before releasing the callback, main waits until the second caller is observed
// suspended or has returned. A suspended state does not identify the exact
// suspension point; this test relies on the current stopping() implementation.
//
// This calls stopping() and not stop(): hpx::local::stop() rejects a second
// caller before it reaches the runtime, and runtime::stop() does not serialize
// the service teardown which follows stopping(). The runtime is torn down once,
// by hpx::local::stop().

#include <hpx/future.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <thread>

namespace {

    // Signaled from hpx_main only after hpx::local::finalize() has returned.
    // Shutdown functions run inside finalize() before it completes; signaling
    // from one would let main change the runtime state while finalize is still
    // running.
    std::promise<void> finalized;
    constexpr std::chrono::seconds deadline(20);

    // On a timeout other threads may still be blocked inside the runtime, so
    // end the process without unwinding or destroying anything.
    void exit_on_timeout(char const* what)
    {
        std::cerr << "timed out waiting for " << what << std::endl;
        std::_Exit(EXIT_FAILURE);
    }

    template <typename T>
    void wait_or_exit(std::future<T> const& f, char const* what)
    {
        if (f.wait_for(deadline) != std::future_status::ready)
        {
            exit_on_timeout(what);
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
    std::promise<void> first_returned;
    std::promise<void> second_returned;
    std::promise<hpx::threads::thread_id_ref_type> second_id;

    std::future<void> const entered_future = entered.get_future();
    std::future<void> const release_future = release.get_future();
    std::future<void> const first_returned_future = first_returned.get_future();
    std::future<void> const second_returned_future =
        second_returned.get_future();
    std::future<hpx::threads::thread_id_ref_type> second_id_future =
        second_id.get_future();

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
    hpx::post([&] {
        // holding a reference keeps the thread data valid for the checks below
        second_id.set_value(
            hpx::threads::thread_id_ref_type(hpx::threads::get_self_id()));
        rt.stopping();
        second_saw_batch_done = batch_done.load();
        second_returned.set_value();
    });
    wait_or_exit(second_id_future, "the second caller to start");
    hpx::threads::thread_id_ref_type second = second_id_future.get();

    // Wait for the second caller to be observed suspended or to return early.
    // The observed state does not identify the exact suspension point.
    auto const limit = std::chrono::steady_clock::now() + deadline;
    while (second_returned_future.wait_for(std::chrono::milliseconds(1)) !=
            std::future_status::ready &&
        hpx::threads::get_thread_state(second.noref()).state() !=
            hpx::threads::thread_schedule_state::suspended)
    {
        if (std::chrono::steady_clock::now() > limit)
        {
            exit_on_timeout("the second caller to suspend or return");
        }
    }

    bool const returned_early =
        second_returned_future.wait_for(std::chrono::seconds(0)) ==
        std::future_status::ready;

    release.set_value();

    wait_or_exit(first_returned_future, "the first caller to return");
    wait_or_exit(second_returned_future, "the second caller to return");
    first.join();
    auto const task_limit = std::chrono::steady_clock::now() + deadline;
    while (hpx::threads::get_thread_state(second.noref()).state() !=
        hpx::threads::thread_schedule_state::terminated)
    {
        if (std::chrono::steady_clock::now() > task_limit)
        {
            exit_on_timeout("the second HPX task to terminate");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    // Release the thread reference before normal runtime shutdown.
    second = hpx::threads::thread_id_ref_type{};

    HPX_TEST(!returned_early);
    HPX_TEST(second_saw_batch_done);

    // Perform normal shutdown after the second HPX task has terminated and
    // the test has released its thread reference.
    HPX_TEST_EQ(hpx::local::stop(), 0);

    return hpx::util::report_errors();
}
