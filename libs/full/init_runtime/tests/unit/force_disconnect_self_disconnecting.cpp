//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A worker locality disconnects itself (hpx::disconnect()) while the console
// removes it (hpx::force_disconnect()). Both paths run the worker's
// pre-shutdown and shutdown functions, so both may find the worker still
// running and start running them. Each list has to run exactly once anyway,
// the shutdown functions after the pre-shutdown functions, and neither path
// may continue stopping the locality while the other one still runs them.
//
// The worker (see disconnect_slowly() in force_disconnect_worker.cpp) counts
// the calls of the shutdown functions it registered and reports a violation
// through its exit code. Two cases, chosen by timing:
//
//  - the removal comes first: hpx::disconnect() has checked that the runtime
//    runs and busy-waits before running the lists, the removal reaches the
//    worker meanwhile and runs them, the pre-shutdown function takes long
//    enough for hpx::disconnect() to reach the lists while it still runs;
//  - hpx::disconnect() comes first: the removal reaches the worker while its
//    pre-shutdown function runs.
//
// The test passes if the timing doesn't work out as planned (on a loaded
// machine, say), it doesn't exercise the overlap then.
//
// Two more cases, for a shutdown function of the removed worker that calls
// the console (see call_console_on_shutdown() in force_disconnect_worker.cpp):
//
//  - a call made right away: hpx::force_disconnect() waits for the shutdown
//    functions to run, so the call has reached the console by the time it
//    returns, and the worker gets the answer;
//  - a call made only after the remover stopped waiting: the worker is
//    removed by then, no answer reaches it, and the call has to fail rather
//    than keep the worker from stopping.
//
// The workers are spawned as separate processes via
// process::launch_connecting_locality(), each listening on a port picked by
// the operating system. This test itself is always run as a single,
// console-only locality.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// The actions below are defined the same way in force_disconnect_worker.cpp,
// which runs them on the workers.

bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// Only the worker's version of this action does something, see there.
void disconnect_slowly(int, int) {}
HPX_PLAIN_ACTION(disconnect_slowly, disconnect_slowly_action)

// Called by the worker's shutdown function, see call_console_on_shutdown().
// Run on this locality only, by the worker's calls: relaxed is enough.
std::atomic<int> shutdown_calls_noted{0};
void note_shutdown_call()
{
    shutdown_calls_noted.fetch_add(1, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(note_shutdown_call, note_shutdown_call_action)

// Only the worker's version of this action does something, see there.
void call_console_on_shutdown(int, bool) {}
HPX_PLAIN_ACTION(call_console_on_shutdown, call_console_on_shutdown_action)

// The launch latch is released before the worker finishes runtime startup.
// Wait for the running state before using it. Returns false if the worker
// doesn't get there in time.
bool wait_for_worker_startup(hpx::id_type const& id)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do
    {
        hpx::future<bool> ready = hpx::async<worker_is_running_action>(id);
        if (ready.wait_until(deadline) != hpx::future_status::ready ||
            ready.has_exception())
        {
            return false;
        }
        if (ready.get())
        {
            return true;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);

    return false;
}

// Ends a worker that is still running when the test gives up early, the
// console would wait for it at shutdown otherwise. Errors are ignored, the
// test has failed already.
void abandon_worker(process::child& worker, hpx::id_type const& id)
{
    if (worker)
    {
        worker.terminate().wait();
    }
    if (id)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::force_disconnect(id, ec);
    }
}

// Launches a new connecting-locality worker process and identifies the
// hpx::id_type it registered as, by diffing the set of known localities before
// and after the launch. The returned id is invalid if the launch failed. The
// worker gets two threads: hpx::disconnect() busy-waits on one of them while
// the other one handles the removal.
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
    if (new_locality && !wait_for_worker_startup(new_locality))
    {
        HPX_TEST_MSG(false, "worker did not finish runtime startup");
        abandon_worker(worker, new_locality);
        new_locality = hpx::id_type();
    }

    return std::make_pair(HPX_MOVE(worker), new_locality);
}

// How long the worker's pre-shutdown function runs, long enough for the
// second path to reach the worker while it runs.
constexpr int pre_shutdown_ms = 3000;

// How long the console waits after asking the worker to disconnect before it
// removes the worker.
constexpr std::chrono::milliseconds removal_delay(1000);

// Makes the worker disconnect itself, hpx::disconnect() waiting local_wait_ms
// before it runs the shutdown functions, and removes the worker after
// removal_delay. The worker's exit code tells whether its shutdown functions
// ran exactly once each.
void test_disconnect_while_removed(
    fs::path const& exe, std::uint64_t const spawn_id, int const local_wait_ms)
{
    auto [worker, id] = launch_worker(exe, spawn_id);
    if (!id)
    {
        abandon_worker(worker, id);
        return;
    }

    hpx::async<disconnect_slowly_action>(id, local_wait_ms, pre_shutdown_ms)
        .get();

    hpx::this_thread::sleep_for(removal_delay);

    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST_EQ(hpx::force_disconnect(id, ec), 0);
    HPX_TEST(!ec);

    // nonzero if a shutdown function list ran twice (or not at all)
    HPX_TEST_EQ(worker.wait_for_exit(hpx::launch::sync), 0);
}

// The worker's shutdown function calls this locality right away: the call
// has arrived by the time hpx::force_disconnect() returned, and the worker
// got the answer (its exit code tells).
void test_shutdown_function_calls_console(
    fs::path const& exe, std::uint64_t const spawn_id)
{
    auto [worker, id] = launch_worker(exe, spawn_id);
    if (!id)
    {
        abandon_worker(worker, id);
        return;
    }

    shutdown_calls_noted.store(0, std::memory_order_relaxed);
    hpx::async<call_console_on_shutdown_action>(id, 0, true).get();

    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST_EQ(hpx::force_disconnect(id, ec), 0);
    HPX_TEST(!ec);
    HPX_TEST_EQ(shutdown_calls_noted.load(std::memory_order_relaxed), 1);

    HPX_TEST_EQ(worker.wait_for_exit(hpx::launch::sync), 0);
}

// The worker's shutdown function calls this locality only after
// hpx::force_disconnect() stopped waiting for it, and removed it: the call
// fails, and the worker stops (its exit code tells). Without that, the worker
// would wait for the answer forever, and so would this test.
void test_shutdown_function_calls_console_late(
    fs::path const& exe, std::uint64_t const spawn_id)
{
    auto [worker, id] = launch_worker(exe, spawn_id);
    if (!id)
    {
        abandon_worker(worker, id);
        return;
    }

    hpx::async<call_console_on_shutdown_action>(id, 7000, false).get();

    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST_EQ(hpx::force_disconnect(id, ec), 0);
    HPX_TEST(!ec);

    HPX_TEST_EQ(worker.wait_for_exit(hpx::launch::sync), 0);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    // a worker ending while the console removes it must not take the console
    // down
    hpx::get_config().tolerate_node_faults(true);

    // find where the HPX core libraries are located
    fs::path base_dir = hpx::util::find_prefix();
    base_dir /= "bin";

    fs::path exe =
        base_dir / "force_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    std::cout << "Launching " << exe << "\n";

    // The removal comes first: hpx::disconnect() checks the runtime's state
    // right away, but runs the shutdown functions only after 3 s, while the
    // removal (after 1 s) runs the pre-shutdown function until 4 s.
    test_disconnect_while_removed(exe, 1, 3000);

    // hpx::disconnect() comes first: it runs the pre-shutdown function right
    // away until 3 s, the removal reaches the worker after 1 s.
    test_disconnect_while_removed(exe, 2, 0);

    // A shutdown function of the removed worker that calls this locality.
    test_shutdown_function_calls_console(exe, 3);
    test_shutdown_function_calls_console_late(exe, 4);

    return hpx::finalize();
}

int main(int const argc, char* argv[])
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

    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}

#endif
