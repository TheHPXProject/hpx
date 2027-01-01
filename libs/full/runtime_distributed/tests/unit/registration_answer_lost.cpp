//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Regression test for #9035: a locality that connects late waits forever if
// the answer to its registration is lost.
//
// The console drops the first answer to the connecting locality's
// registration (through a test hook in big_boot_barrier, see
// HPX_TEST_DROP_FIRST_REGISTRATION_ANSWER). The worker repeats its
// registration with the same registration id; the root must answer the
// repetition with the stored answer instead of ignoring it. The test
// launches itself as the connecting locality, like released_cores.cpp.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <utility>

#if defined(HPX_WINDOWS)
#include <cstring>
#endif

namespace process = hpx::components::process;

// The environment variable that makes this executable run as a worker
constexpr char const* worker_variable =
    "HPX_REGISTRATION_ANSWER_LOST_TEST_WORKER";

// The test hook in big_boot_barrier that makes the root drop the first
// registration answer
constexpr char const* drop_variable =
    "HPX_TEST_DROP_FIRST_REGISTRATION_ANSWER";

void set_env(char const* name, char const* value)
{
#if defined(HPX_WINDOWS)
    ::_putenv_s(name, value);
#else
    ::setenv(name, value, 1);
#endif
}

void unset_env(char const* name)
{
#if defined(HPX_WINDOWS)
    ::_putenv_s(name, "");
#else
    ::unsetenv(name);
#endif
}

std::atomic<bool> leave_now(false);

void leave()
{
    leave_now.store(true, std::memory_order_release);
}
HPX_PLAIN_ACTION(leave, leave_action)

std::uint32_t ping_locality()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(ping_locality, ping_locality_action)

// Runs until the console tells it to leave.
int worker_main(int, char**)
{
    while (!leave_now.load(std::memory_order_acquire))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return hpx::disconnect();
}

int test_main(int, char**)
{
    // Make the root locality drop the first answer to the worker's
    // registration, as if the answer parcel had been lost.
    set_env(drop_variable, "1");

    process::child worker = process::launch_connecting_locality(
        hpx::launch::async, hpx::util::get_executable_filename(),
        {"--hpx:threads=1"}, {std::string(worker_variable) + "=1"});

    hpx::future<hpx::id_type> locality = worker.locality();
    bool const connected =
        locality.wait_for(std::chrono::seconds(30)) == hpx::future_status::ready;

    // The original answer was already dropped, no registration is expected
    // while this runs.
    unset_env(drop_variable);

    if (!connected)
    {
        worker.terminate(hpx::launch::sync);
        HPX_TEST_MSG(false, "the connecting locality did not register after "
                            "the answer to its registration was lost");
        return hpx::finalize();
    }

    hpx::id_type const id = locality.get();
    HPX_TEST(id);
    if (id)
    {
        // the locality is usable through HPX actions
        hpx::future<std::uint32_t> ping =
            hpx::async<ping_locality_action>(id);
        bool const ready =
            ping.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready;
        HPX_TEST(ready);
        if (ready)
        {
            HPX_TEST_EQ(ping.get(), hpx::naming::get_locality_id_from_id(id));
        }

        hpx::post(leave_action(), id);
        hpx::future<int> exit = worker.wait_for_exit();
        bool const exited =
            exit.wait_for(std::chrono::seconds(30)) == hpx::future_status::ready;
        if (!exited)
        {
            worker.terminate(hpx::launch::sync);
        }
        HPX_TEST(exited);
        if (exited)
        {
            HPX_TEST_EQ(exit.get(), 0);
        }
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;

    if (std::getenv(worker_variable) != nullptr)
    {
        // connect to the running test as another locality
        init_args.mode = hpx::runtime_mode::connect;
        init_args.cfg = {"hpx.run_hpx_main!=1"};
        return hpx::init(&worker_main, argc, argv, init_args);
    }

    init_args.cfg = {"hpx.expect_connecting_localities!=1"};
    HPX_TEST_EQ_MSG(hpx::init(&test_main, argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
