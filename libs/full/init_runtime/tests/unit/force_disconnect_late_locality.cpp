//  Copyright (c) 2026 Rohan Pattanayak
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Regression test for #8251: after the console force-disconnected a locality
// whose process was killed, the localities that were still running could not
// reach a locality that connected afterwards. Their calls to it got no answer
// and no error, while the console and the new locality itself were not
// affected.
//
// The console starts two workers, A and B, and lets B talk to A, so B holds a
// connection to A. It then kills A's process, force-disconnects A, and starts
// a third worker, C. B, which was running all along, must be able to call C.
//
// The workers are spawned as separate processes (see
// force_disconnect_worker.cpp) via process::launch_connecting_locality(),
// each listening on a port picked by the operating system. This test itself
// is always run as a single, console-only locality.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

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

// Returns the id of the locality it runs on.
std::uint32_t ping_locality()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(ping_locality, ping_locality_action)

bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// Calls `target` from the locality this action runs on. Returns zero if the
// call returned target's id, -1 if it got no answer within timeout_ms, -2 if
// it returned another id, or the error it failed with.
int ping_from_here(hpx::id_type const& target, int const timeout_ms)
{
    hpx::future<std::uint32_t> f = hpx::async<ping_locality_action>(target);
    if (f.wait_for(std::chrono::milliseconds(timeout_ms)) !=
        hpx::future_status::ready)
    {
        return -1;
    }

    try
    {
        return f.get() == hpx::naming::get_locality_id_from_id(target) ? 0 : -2;
    }
    catch (hpx::exception const& e)
    {
        return static_cast<int>(e.get_error());
    }
}
HPX_PLAIN_ACTION(ping_from_here, ping_from_here_action)

// How long a worker waits for an answer from another worker. The calls that
// failed in #8251 got no answer at all, a working call answers within
// milliseconds.
constexpr int ping_timeout_ms = 10000;

// How long the console waits for a worker to report the outcome of its call,
// on top of ping_timeout_ms.
constexpr std::chrono::seconds report_margin(10);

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
// and after the launch. The returned id is invalid if the launch failed.
std::pair<process::child, hpx::id_type> launch_worker(
    fs::path const& exe, std::uint64_t const spawn_id)
{
    std::unordered_set<hpx::id_type> before;
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        before.insert(id);
    }

    process::child worker = process::launch_connecting_locality(
        fs::to_string(exe), {"--hpx:threads=1"}, {}, spawn_id);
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

// Asks `caller` to call `target` and returns what it reported (see
// ping_from_here()), or -1 if the report itself did not arrive in time.
int ping_from(hpx::id_type const& caller, hpx::id_type const& target)
{
    hpx::future<int> f =
        hpx::async<ping_from_here_action>(caller, target, ping_timeout_ms);
    if (f.wait_for(std::chrono::milliseconds(ping_timeout_ms) +
            report_margin) != hpx::future_status::ready)
    {
        return -1;
    }
    return f.get();
}

void test_running_locality_reaches_late_locality(fs::path const& exe)
{
    auto [worker_a, a] = launch_worker(exe, 1);
    auto [worker_b, b] = launch_worker(exe, 2);
    if (!a || !b)
    {
        abandon_worker(worker_a, a);
        abandon_worker(worker_b, b);
        return;
    }

    // B talks to A, so it holds a connection to A when A goes away.
    HPX_TEST_EQ(ping_from(b, a), 0);

    worker_a.terminate(hpx::launch::sync);

    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST_EQ(hpx::force_disconnect(a, ec), 0);
    HPX_TEST(!ec);

    auto [worker_c, c] = launch_worker(exe, 3);
    if (!c)
    {
        abandon_worker(worker_c, c);
        abandon_worker(worker_b, b);
        return;
    }

    // The console and C itself are not affected.
    constexpr ping_locality_action ping;
    HPX_TEST_EQ(ping(c), hpx::naming::get_locality_id_from_id(c));
    HPX_TEST_EQ(ping_from(c, b), 0);

    // B, which was running before A was removed, must reach C as well.
    HPX_TEST_EQ(ping_from(b, c), 0);

    HPX_TEST_EQ(hpx::force_disconnect(c, ec), 0);
    HPX_TEST(!ec);
    HPX_TEST_EQ(worker_c.wait_for_exit(hpx::launch::sync), 0);

    HPX_TEST_EQ(hpx::force_disconnect(b, ec), 0);
    HPX_TEST(!ec);
    HPX_TEST_EQ(worker_b.wait_for_exit(hpx::launch::sync), 0);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    // the killed worker must not take the console down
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

    test_running_locality_reaches_late_locality(exe);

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
