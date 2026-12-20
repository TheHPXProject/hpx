//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality must be able to leave (hpx::disconnect) in bounded time even if
// an observer registered with its supervision manager never answers a
// notification, as happens if the observer's locality dies without its
// connection reporting an error.
//
// Two worker localities are launched (see
// supervision_leave_stuck_observer_worker.cpp). The first one registers an
// observer for a target tracked by the second one, whose callback never
// returns. Registering does not wait for the notification of the target's
// current state to be delivered (it used to, holding a thread of the tracking
// locality forever). The tracking locality is then asked to leave: it has to
// disconnect and exit, although its notification to the stuck observer never
// completes; leaving completes such calls (and every call made later) with
// hpx::error::locality_was_disconnected once the other localities have
// dropped the leaving one.
//
// The workers are separate processes launched with
// process::launch_connecting_locality(), since only a locality that connected
// late can leave with hpx::disconnect.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/supervision.hpp>

#include "supervision_test_helpers.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// generous, for loaded CI machines; leaving used to never finish
constexpr std::chrono::seconds test_deadline{60};

// The actions invoked on the workers, see
// supervision_leave_stuck_observer_worker.cpp.
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

hpx::id_type register_stuck_observer(hpx::id_type const&, hpx::id_type const&)
{
    return hpx::invalid_id;
}
HPX_PLAIN_ACTION(register_stuck_observer, register_stuck_observer_action)

bool stuck_callback_entered()
{
    return false;
}
HPX_PLAIN_ACTION(stuck_callback_entered, stuck_callback_entered_action)

void release_stuck_callback() {}
HPX_PLAIN_ACTION(release_stuck_callback, release_stuck_callback_action)

void leave() {}
HPX_PLAIN_ACTION(leave, leave_action)

// Returns whether the worker finished its runtime startup in time.
bool wait_for_worker_startup(hpx::id_type const& id)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do
    {
        hpx::future<bool> ready = hpx::async<worker_is_running_action>(id);
        if (ready.wait_until(deadline) != hpx::future_status::ready)
        {
            break;
        }
        // The call fails if the worker went away meanwhile: it didn't start
        // then. Don't let that throw past the cleanup in launch_worker().
        hpx::error_code ec(hpx::throwmode::lightweight);
        bool const running = ready.get(ec);
        if (ec)
        {
            break;
        }
        if (running)
        {
            return true;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);

    return false;
}

// Stops a worker that doesn't do what it should: the test must not wait for
// it (hpx::finalize() would wait for its locality to stop as well).
void stop_worker(process::child& worker, hpx::id_type const& locality)
{
    worker.terminate(hpx::launch::sync);
    if (locality)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::force_disconnect(locality, ec);
    }
}

// Launches a worker process and identifies the locality it registered as by
// diffing the set of known localities before and after the launch. Returns an
// invalid id (and stops the worker) if it didn't start.
std::pair<process::child, hpx::id_type> launch_worker(
    fs::path const& exe, std::uint64_t const spawn_id)
{
    std::unordered_set<hpx::id_type> before;
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        before.insert(id);
    }

    process::child worker = process::launch_connecting_locality(
        fs::to_string(exe), {"--hpx:threads=2"}, {}, spawn_id);
    worker.wait();
    HPX_TEST(worker);

    hpx::id_type new_locality;
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        if (!before.contains(id))
        {
            new_locality = id;
            break;
        }
    }
    HPX_TEST(new_locality);

    bool const started = new_locality && wait_for_worker_startup(new_locality);
    HPX_TEST(started);
    if (!started)
    {
        stop_worker(worker, new_locality);
        new_locality = hpx::invalid_id;
    }

    return std::make_pair(HPX_MOVE(worker), new_locality);
}

// Returns whether the worker exited with exit code 0 before the deadline.
bool exits_in_time(process::child& worker)
{
    hpx::future<int> exited = worker.wait_for_exit();
    if (exited.wait_for(test_deadline) != hpx::future_status::ready)
    {
        return false;
    }
    return exited.get() == 0;
}

// Returns whether the tracking locality left in time.
bool test_leave_with_stuck_observer(hpx::id_type const& observer_locality,
    hpx::id_type const& tracking_locality, process::child& tracking_worker)
{
    // a target with a state, so that a new observer gets a notification
    hpx::id_type const target = make_test_target();
    hpx::supervision::publish_event(hpx::launch::sync, tracking_locality,
        target, hpx::supervision::event::started);

    // registering does not wait for the stuck callback
    hpx::future<hpx::id_type> registration =
        hpx::async<register_stuck_observer_action>(
            observer_locality, tracking_locality, target);
    bool const registered =
        registration.wait_for(test_deadline) == hpx::future_status::ready;
    HPX_TEST(registered);
    if (!registered)
    {
        return false;
    }
    HPX_TEST(registration.get());

    // the notification is on its way and stays there
    HPX_TEST(wait_until(
        [&] {
            return hpx::async<stuck_callback_entered_action>(observer_locality)
                .get();
        },
        test_deadline));

    hpx::post<leave_action>(tracking_locality);

    bool const left = exits_in_time(tracking_worker);
    HPX_TEST(left);
    return left;
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    // enable fault tolerance
    hpx::get_config().tolerate_node_faults(true);

    // find where the HPX core libraries are located
    fs::path base_dir = hpx::util::find_prefix();
    base_dir /= "bin";

    fs::path exe = base_dir /
        "supervision_leave_stuck_observer_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    std::cout << "Launching " << exe << "\n";

    auto [observer_worker, observer_locality] = launch_worker(exe, 1);

    // Launching the second worker throws if its process can't be started:
    // don't leave the first one running then.
    std::pair<process::child, hpx::id_type> tracking;
    try
    {
        tracking = launch_worker(exe, 2);
    }
    catch (...)
    {
        if (observer_locality)
        {
            stop_worker(observer_worker, observer_locality);
        }
        throw;
    }
    auto& [tracking_worker, tracking_locality] = tracking;

    // A call of the test that throws (registering the observer, asking the
    // observer's locality, or waiting for the exit of the tracking locality)
    // fails the test, but doesn't skip the cleanup below: both workers are
    // still ended then.
    bool tracking_left = false;
    if (observer_locality && tracking_locality)
    {
        try
        {
            tracking_left = test_leave_with_stuck_observer(
                observer_locality, tracking_locality, tracking_worker);
        }
        catch (std::exception const& e)
        {
            HPX_TEST_MSG(false, e.what());
        }
    }

    if (!tracking_left && tracking_locality)
    {
        // don't wait for a locality that doesn't leave
        stop_worker(tracking_worker, tracking_locality);
    }

    if (observer_locality)
    {
        hpx::post<release_stuck_callback_action>(observer_locality);
        hpx::post<leave_action>(observer_locality);

        bool const observer_left = exits_in_time(observer_worker);
        HPX_TEST(observer_left);
        if (!observer_left)
        {
            stop_worker(observer_worker, observer_locality);
        }
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("launch,l", value<std::string>(),
         "the process that will be launched and which connects back");
    // clang-format on

    std::vector<std::string> const cfg = {
        "hpx.expect_connecting_localities!=1"};

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
