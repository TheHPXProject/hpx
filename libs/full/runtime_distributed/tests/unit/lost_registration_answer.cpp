//  Copyright (c) 2026 Rohan Pattanayak
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality that connects to a running application repeats its registration
// until the root locality answers it (#9035). This test checks that:
//
// - it connects after its next attempt if the first answer is lost, and is
//   registered only once,
// - it ignores a second answer, which it gets if the first one was only late.
//
// Launches itself as connecting localities.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

namespace process = hpx::components::process;

// The environment variable that makes this executable run as a worker
constexpr char const* worker_variable =
    "HPX_LOST_REGISTRATION_ANSWER_TEST_WORKER";

// How long a worker may take to connect before it is considered hung. It
// repeats its registration after 5 s.
constexpr std::chrono::seconds connect_timeout(60);

std::uint32_t worker_id()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(worker_id, worker_id_action)

std::atomic<bool> leave_now(false);

void leave()
{
    leave_now.store(true, std::memory_order_release);
}
HPX_PLAIN_ACTION(leave, leave_action)

// Runs until it is asked to leave
int worker_main(int, char**)
{
    while (!leave_now.load(std::memory_order_acquire))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return hpx::disconnect();
}

// How many times the root locality has answered, and the locality id it has
// given out with the first and with the last answer
std::atomic<std::size_t> num_answers(0);
std::atomic<std::uint32_t> first_id(0);
std::atomic<std::uint32_t> last_id(0);

// Launches a worker whose first answer is sent the given number of times, all
// others are sent once. Checks that it connects and runs actions, and sends it
// away. Returns false if it didn't connect.
bool launch_one(std::size_t const first_answer)
{
    num_answers.store(0);
    hpx::agas::testing::set_late_answer_hook(
        [first_answer](std::uint32_t const locality_id) -> std::size_t {
            last_id.store(locality_id);
            if (num_answers.fetch_add(1) == 0)
            {
                first_id.store(locality_id);
                return first_answer;
            }
            return 1;
        });

    process::child worker = process::launch_connecting_locality(
        hpx::launch::async, hpx::util::get_executable_filename(),
        {"--hpx:threads=1"}, {std::string(worker_variable) + "=1"});
    hpx::future<hpx::id_type> connected = worker.locality();

    if (connected.wait_for(connect_timeout) == hpx::future_status::timeout)
    {
        // it would outlive this test otherwise
        std::cerr << "the worker didn't connect, it most likely hangs\n";
        worker.terminate(hpx::launch::sync);
        return false;
    }
    if (connected.has_exception())
    {
        std::cerr << "the worker ended before it connected: "
                  << hpx::get_error_what(connected.get_exception_ptr()) << "\n";
        return false;
    }

    hpx::id_type const id = connected.get();
    std::uint32_t const locality_id = hpx::naming::get_locality_id_from_id(id);

    // all answers were for the same locality, the only one that was registered
    HPX_TEST_EQ(first_id.load(), locality_id);
    HPX_TEST_EQ(last_id.load(), locality_id);
    HPX_TEST_EQ(
        hpx::find_remote_localities().size(), static_cast<std::size_t>(1));

    HPX_TEST_EQ(worker_id_action()(id), locality_id);

    hpx::post(leave_action(), id);
    HPX_TEST_EQ(worker.wait_for_exit(hpx::launch::sync), 0);

    // a locality that disconnected is removed from AGAS, but that is not
    // synchronously reflected here
    auto const deadline = std::chrono::steady_clock::now() + connect_timeout;
    while (!hpx::find_remote_localities().empty() &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST(hpx::find_remote_localities().empty());

    return true;
}

int test_main(int, char**)
{
    // the first answer is lost, the repeated registration is answered again
    bool connected = launch_one(0);
    if (connected)
    {
        HPX_TEST_LTE(static_cast<std::size_t>(2), num_answers.load());

        // the first answer arrives twice
        connected = launch_one(2);
    }

    if (!connected)
    {
        // the application can't shut down anymore, a locality is missing
        HPX_TEST(false);
        hpx::util::report_errors();
        std::_Exit(EXIT_FAILURE);
    }

    hpx::agas::testing::set_late_answer_hook({});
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
