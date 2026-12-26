//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An observer registered for a target that has a state gets the notification
// of that state without the registration waiting for it, and every later
// event for the target is delivered to that observer only after it. If the
// observer's locality dies after it got that notification, but before it
// replied, no send fails that would tell, and the reply never comes. The
// supervision manager tracking the target has to find out that the locality
// is lost and drop the observer instead of letting the next event wait for
// the reply forever, also if node faults are not tolerated.
//
// Two worker localities are launched. The first one registers an observer
// for a target tracked by the second one, whose callback never returns, and
// is killed while that callback handles the notification of the target's
// current state. The next event published for the target has to be applied
// in bounded time, an observer living on the console still receives it, and
// the dropped observer's handle is no longer known to the second worker.
//
// The workers are separate processes (see
// supervision_observer_force_disconnect_worker.cpp) launched with
// process::launch_connecting_locality(): the killed one is force-disconnected
// at the end, so that the shutdown doesn't wait for it, which works for a
// locality that connected late only.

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

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// generous, for loaded CI machines; the event used to wait forever
constexpr std::chrono::seconds test_deadline{60};

// The actions invoked on the workers, see
// supervision_observer_force_disconnect_worker.cpp.
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

hpx::id_type register_blocking_observer_here(
    hpx::id_type const&, hpx::id_type const&)
{
    return hpx::invalid_id;
}
HPX_PLAIN_ACTION(
    register_blocking_observer_here, register_blocking_observer_here_action)

bool blocking_observer_entered()
{
    return false;
}
HPX_PLAIN_ACTION(blocking_observer_entered, blocking_observer_entered_action)

void wait_for_worker_startup(hpx::id_type const& id)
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
        if (ready.get())
        {
            return;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);

    HPX_THROW_EXCEPTION(hpx::error::invalid_status, "wait_for_worker_startup",
        "worker did not finish runtime startup");
}

// Launches a worker process and identifies the locality it registered as by
// diffing the set of known localities before and after the launch.
std::pair<process::child, hpx::id_type> launch_worker(
    fs::path const& exe, std::uint64_t const spawn_id)
{
    std::vector<hpx::id_type> const known = hpx::find_all_localities();
    std::unordered_set<hpx::id_type> const before(known.begin(), known.end());

    process::child worker = process::launch_connecting_locality(
        fs::to_string(exe), {"--hpx:threads=1"}, {}, spawn_id);
    worker.wait();
    HPX_TEST(worker);

    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    auto const it = std::ranges::find_if(localities,
        [&](hpx::id_type const& id) { return !before.contains(id); });
    hpx::id_type const new_locality =
        it != localities.end() ? *it : hpx::invalid_id;
    HPX_TEST(new_locality);
    if (new_locality)
    {
        wait_for_worker_startup(new_locality);
    }

    return std::make_pair(HPX_MOVE(worker), new_locality);
}

void test_observer_lost_before_reply(hpx::id_type const& observer_process,
    hpx::id_type const& observer_locality,
    hpx::id_type const& tracking_locality)
{
    if (!observer_locality || !tracking_locality)
    {
        return;
    }

    // a target with a state, so that a new observer gets a notification
    hpx::id_type const target = make_test_target();
    hpx::supervision::publish_event(hpx::launch::sync, tracking_locality,
        target, hpx::supervision::event::started);

    // an observer living on the console, which stays connected
    auto const running_seen = std::make_shared<std::atomic<std::size_t>>(0);
    hpx::id_type const healthy_handle = hpx::supervision::register_observer(
        hpx::launch::sync, tracking_locality, target,
        [running_seen](
            hpx::supervision::lifecycle_event_notification const& n) {
            if (n.event == hpx::supervision::event::running)
            {
                running_seen->fetch_add(1, std::memory_order_relaxed);
            }
            return true;
        });

    // an observer living on the locality that is killed below, whose
    // callback doesn't return
    constexpr register_blocking_observer_here_action register_here;
    hpx::id_type const dropped_handle =
        register_here(observer_locality, tracking_locality, target);
    HPX_TEST(dropped_handle);

    // the notification of the target's current state arrived, and stays
    // unanswered
    HPX_TEST(wait_until(
        [&] {
            return hpx::async<blocking_observer_entered_action>(
                observer_locality)
                .get();
        },
        test_deadline));

    // kill the observer's locality, without telling anybody, and wait until
    // its process is gone
    process::child observer_worker(observer_process);
    observer_worker.terminate(hpx::launch::sync);
    [[maybe_unused]] int const exit_code =
        observer_worker.wait_for_exit(hpx::launch::sync);

    // this used to wait forever for the reply of the killed observer: the
    // synchronous publication waits for all observers (the asynchronous one
    // returns once the event is recorded), on a thread of its own, so that
    // the test can give up after test_deadline
    hpx::future<hpx::supervision::publish_result> publish =
        hpx::async([tracking_locality, target]() {
            return hpx::supervision::publish_event(hpx::launch::sync,
                tracking_locality, target, hpx::supervision::event::running);
        });
    bool const published =
        publish.wait_for(test_deadline) == hpx::future_status::ready;
    HPX_TEST(published);
    if (!published)
    {
        return;
    }
    HPX_TEST(publish.get() == hpx::supervision::publish_result::applied);

    // the target was not marked failed
    auto const state = hpx::supervision::query_state(
        hpx::launch::sync, tracking_locality, target);
    HPX_TEST(state.last_event == hpx::supervision::event::running);
    HPX_TEST(!state.ec);

    HPX_TEST_EQ(running_seen->load(), static_cast<std::size_t>(1));

    // the dropped observer's handle is no longer known
    hpx::error_code dropped_ec(hpx::throwmode::lightweight);
    hpx::supervision::unregister_observer(
        hpx::launch::sync, tracking_locality, dropped_handle, dropped_ec);
    HPX_TEST_EQ(
        dropped_ec.value(), static_cast<int>(hpx::error::bad_parameter));

    hpx::error_code healthy_ec(hpx::throwmode::lightweight);
    hpx::supervision::unregister_observer(
        hpx::launch::sync, tracking_locality, healthy_handle, healthy_ec);
    HPX_TEST(!healthy_ec);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    // Node faults are deliberately not tolerated: the lost observer has to
    // be recognized all the same.

    // find where the HPX core libraries are located
    fs::path base_dir = hpx::util::find_prefix();
    base_dir /= "bin";

    fs::path exe = base_dir /
        "supervision_observer_force_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    std::cout << "Launching " << exe << "\n";

    auto [observer_worker, observer_locality] = launch_worker(exe, 1);
    auto [tracking_worker, tracking_locality] = launch_worker(exe, 2);

    // A call of the test that throws fails the test, but doesn't skip the
    // cleanup below.
    try
    {
        // the process component of the observer's worker is passed by its
        // id, as HPX_SUPERVISION_TEST_RUN prints the arguments
        HPX_SUPERVISION_TEST_RUN(test_observer_lost_before_reply,
            observer_worker.get_id(), observer_locality, tracking_locality);
    }
    catch (std::exception const& e)
    {
        HPX_TEST_MSG(false, e.what());
    }

    // the killed locality is still known to AGAS, remove it
    if (observer_locality)
    {
        // the test may have returned before it killed the worker
        try
        {
            observer_worker.terminate(hpx::launch::sync);
        }
        catch (std::exception const& e)
        {
            // it was killed already
            std::cout << "the worker is gone already: " << e.what() << "\n";
        }

        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST_EQ(hpx::force_disconnect(observer_locality, ec), 0);
        HPX_TEST(!ec);
    }

    if (tracking_locality)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST_EQ(hpx::force_disconnect(tracking_locality, ec), 0);
        HPX_TEST(!ec);
    }
    HPX_TEST_EQ(tracking_worker.wait_for_exit(hpx::launch::sync), 0);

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
