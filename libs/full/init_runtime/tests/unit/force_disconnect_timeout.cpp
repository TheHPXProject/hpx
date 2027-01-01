//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::force_disconnect waits for the removed locality to shut down for the
// time the caller gives:
//
// - A locality whose process doesn't answer any more is removed at once if the
//   time is zero, also if another locality than the console asks for it. The
//   default is to wait for a few seconds.
// - A locality that answers is waited for only until it has shut down, however
//   long the time is.
//
// The workers are separate processes (see force_disconnect_worker.cpp)
// launched with process::launch_connecting_locality().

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
#include <hpx/modules/timing.hpp>

#include <chrono>
#include <csignal>
#include <cstdint>
#include <iostream>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// The actions are defined the same way in force_disconnect_worker.cpp, which
// runs them on the workers.
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

void freeze_locality()
{
#if !defined(HPX_WINDOWS)
    std::raise(SIGSTOP);
#endif
}
HPX_PLAIN_ACTION(freeze_locality, freeze_locality_action)

int force_disconnect_within_from_here(
    hpx::id_type const& locality, int const timeout_ms)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    int const result = hpx::force_disconnect(
        locality, std::chrono::milliseconds(timeout_ms), ec);
    if (result != 0 && !ec)
    {
        return -1;
    }
    return ec.value();
}
HPX_PLAIN_ACTION(
    force_disconnect_within_from_here, force_disconnect_within_from_here_action)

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

// Less than the default time, which is 5 s
constexpr double at_once_s = 4.0;

// Lets the worker's process hang, so that it can't answer. The call never
// returns, so nobody waits for it.
void freeze(hpx::id_type const& id)
{
    hpx::post<freeze_locality_action>(id);
    hpx::this_thread::sleep_for(std::chrono::seconds(1));
}

void test_no_answer(fs::path const& exe, bool const from_worker)
{
#if !defined(HPX_WINDOWS)
    auto [hanging, target] = launch_worker(exe, from_worker ? 1 : 3);
    auto [helper, other] = launch_worker(exe, from_worker ? 2 : 4);
    if (!target || !other)
    {
        abandon_worker(hanging, target);
        abandon_worker(helper, other);
        return;
    }

    freeze(target);

    hpx::chrono::high_resolution_timer const timer;
    hpx::error_code ec(hpx::throwmode::lightweight);
    if (from_worker)
    {
        // the console does it, with the time given to the worker
        HPX_TEST_EQ(
            force_disconnect_within_from_here_action()(other, target, 0), 0);
    }
    else
    {
        HPX_TEST_EQ(
            hpx::force_disconnect(target, std::chrono::seconds(0), ec), 0);
        HPX_TEST(!ec);
    }
    HPX_TEST_LT(timer.elapsed(), at_once_s);

    hanging.terminate(hpx::launch::sync);
    [[maybe_unused]] int const killed =
        hanging.wait_for_exit(hpx::launch::sync);

    // the other one still works, and is removed as usual
    HPX_TEST(worker_is_running_action()(other));
    HPX_TEST_EQ(hpx::force_disconnect(other, ec), 0);
    HPX_TEST(!ec);
    HPX_TEST_EQ(helper.wait_for_exit(hpx::launch::sync), 0);
#endif
}

void test_answer(fs::path const& exe)
{
    auto [worker, target] = launch_worker(exe, 5);
    if (!target)
    {
        abandon_worker(worker, target);
        return;
    }

    // no clock can represent this time
    hpx::chrono::high_resolution_timer const timer;
    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST_EQ(hpx::force_disconnect(
                    target, (std::chrono::steady_clock::duration::max) (), ec),
        0);
    HPX_TEST(!ec);
    HPX_TEST_LT(timer.elapsed(), 60.0);
    HPX_TEST_EQ(worker.wait_for_exit(hpx::launch::sync), 0);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    // the hanging worker must not take the console down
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

    test_no_answer(exe, true);
    test_no_answer(exe, false);
    test_answer(exe);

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
