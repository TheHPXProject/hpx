//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A parcel sent without a write handler of its own gets the default one, which
// the parcel layer recognizes and skips: the installed parcel write handler has
// already seen the error. That recognition used to fail for parcels made
// outside of the parcelset module, as each module has its own vtables of
// hpx::function. The default handler then ran and rethrew an error that the
// installed handler hadn't taken, on a thread of the parcelport, which ended
// the program, although nothing waited for the parcel.
//
// This test sends such parcels from the test itself (another module than
// parcelset) to a locality whose process has been killed, but which is still
// known: sending to it fails, and the error isn't handled. The test passes if
// the program survives this, and if the sends have actually failed.
//
// The other locality is a worker process started with
// process::launch_connecting_locality() (see force_disconnect_worker.cpp), as
// this test runs as a single locality.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <system_error>
#include <unordered_set>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// The same actions as in force_disconnect_worker.cpp, so the worker knows them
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

// How long a parcel to the killed locality may take to fail
constexpr std::chrono::seconds send_error_timeout(5);

// The launch latch is released before the worker has finished starting its
// runtime, so wait until it runs
bool wait_for_worker_startup(hpx::id_type const& id)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do
    {
        hpx::future<bool> ready = hpx::async<worker_is_running_action>(id);
        if (ready.wait_until(deadline) != hpx::future_status::ready)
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

void test_unhandled_send_error(fs::path const& exe)
{
    // Without fault tolerance, the installed parcel write handler leaves the
    // errors of sends to a locality that is still known unhandled
    hpx::get_config().tolerate_node_faults(false);

    // Start the worker, and find its id as the one that wasn't there before
    std::unordered_set<hpx::id_type> before;
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        before.insert(id);
    }

    process::child worker = process::launch_connecting_locality(
        fs::to_string(exe), {"--hpx:threads=1"}, {}, 0);
    worker.wait();
    HPX_TEST(worker);

    hpx::id_type target;
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        if (!before.contains(id))
        {
            target = id;
            break;
        }
    }
    HPX_TEST(target);
    if (!target || !wait_for_worker_startup(target))
    {
        HPX_TEST_MSG(false, "the worker didn't start");
        return;
    }

    // A call that succeeds, so that connections to the worker are cached
    constexpr ping_locality_action ping;
    HPX_TEST_EQ(ping(target), hpx::naming::get_locality_id_from_id(target));

    // Kill the worker. It stays known to AGAS until it is removed below.
    worker.terminate(hpx::launch::sync);

    // Each connection still cached for the worker fails its first write and
    // is evicted, so up to HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY rounds can
    // be spent that way; the round after them has to connect anew, which fails
    // as well. Each round sends a parcel without a handler, whose error nobody
    // handles, and then a probe with a handler of its own, which tells when the
    // round is over and whether sending failed.
    constexpr std::size_t rounds = HPX_PARCEL_MAX_CONNECTIONS_PER_LOCALITY + 1;

    struct probe_state
    {
        std::atomic<bool> completed = false;
        std::atomic<bool> failed = false;
    };

    std::size_t failed_sends = 0;
    for (std::size_t i = 0; i != rounds; ++i)
    {
        // Made here, in the module of this test: before the fix, its default
        // write handler wasn't recognized, and the failed send ended the
        // program
        hpx::post<ping_locality_action>(target);

        // A probe that times out leaves its handler pending, so the handler
        // keeps the state alive on its own
        auto probe = std::make_shared<probe_state>();
        hpx::post_cb<ping_locality_action>(
            target, [probe](std::error_code const& ec, auto const&) {
                probe->failed.store(
                    static_cast<bool>(ec), std::memory_order_relaxed);
                probe->completed.store(true, std::memory_order_release);
            });

        auto const deadline =
            std::chrono::steady_clock::now() + send_error_timeout;
        while (!probe->completed.load(std::memory_order_acquire) &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        if (probe->failed.load(std::memory_order_relaxed))
        {
            ++failed_sends;
        }
    }

    // The sends must actually have failed, or this test checks nothing
    HPX_TEST_LT(static_cast<std::size_t>(0), failed_sends);

    // Give the parcels without a handler time to fail as well. Before the fix,
    // the program would have ended by now.
    hpx::this_thread::sleep_for(std::chrono::milliseconds(500));
    HPX_TEST(hpx::is_running());

    // Remove the killed worker, so that ending this program doesn't try to
    // reach it
    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST_EQ(hpx::force_disconnect(target, ec), 0);
    HPX_TEST(!ec);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    // the worker is next to the HPX libraries, unless given
    fs::path exe = hpx::util::find_prefix();
    exe /= "bin";
    exe /= "force_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    test_unhandled_send_error(exe);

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

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};

    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}

#endif
