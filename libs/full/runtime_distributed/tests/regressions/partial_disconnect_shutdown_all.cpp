//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A worker locality can be gone (its disconnect failed part way or it was lost)
// while AGAS still lists it. Shutting down the application has to shut down
// the remaining worker localities anyway.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/program_options.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/agas/addressing_service.hpp>
#include <hpx/modules/parcelset.hpp>
#include <hpx/runtime_distributed/applier.hpp>

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

void ping_locality() {}
HPX_PLAIN_ACTION(ping_locality, ping_locality_action)

void exit_later(int) {}
HPX_PLAIN_ACTION(exit_later, exit_later_action)

std::string marker_path;

bool wait_for_worker_startup(hpx::id_type const& id)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do
    {
        hpx::future<void> ready = hpx::async<ping_locality_action>(id);
        if (ready.wait_for(std::chrono::milliseconds(100)) ==
            hpx::future_status::ready)
        {
            try
            {
                ready.get();
                return true;
            }
            catch (hpx::exception const&)
            {
                hpx::this_thread::yield();
            }
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);

    return false;
}

std::pair<process::child, hpx::id_type> launch_worker(fs::path const& exe,
    std::vector<std::string> const& extra_args, std::uint64_t const spawn_id)
{
    std::unordered_set<hpx::id_type> before;
    for (hpx::id_type const& id : hpx::find_all_localities())
    {
        before.insert(id);
    }

    std::vector<std::string> args = {"--hpx:threads=1"};
    args.insert(args.end(), extra_args.begin(), extra_args.end());

    process::child worker = process::launch_connecting_locality(
        fs::to_string(exe), args, {}, spawn_id);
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
        worker.terminate(hpx::launch::sync);
        new_locality = hpx::id_type();
    }
    return std::make_pair(std::move(worker), new_locality);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    fs::path exe = hpx::util::find_prefix();
    exe /= "bin";
    exe /= "partial_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    marker_path = fs::to_string(
        fs::temp_directory_path() / "hpx_partial_disconnect_marker.txt");
    std::error_code ec;
    fs::remove(marker_path, ec);

    auto [broken_worker, broken] = launch_worker(exe, {}, 1);
    auto [healthy_worker, healthy] =
        launch_worker(exe, {"--marker-file=" + marker_path}, 2);

    // Keep the child components alive until the runtime stops.
    static auto* children = new std::vector<hpx::id_type>();
    if (broken_worker)
    {
        children->push_back(broken_worker.get_id());
    }
    if (healthy_worker)
    {
        children->push_back(healthy_worker.get_id());
    }

    if (broken && healthy)
    {
        // This worker ends by itself if shutdown never reaches it.
        hpx::async<exit_later_action>(broken, 8000).get();

        // Make the worker look like a locality whose disconnect failed after
        // the other localities dropped their connection caches to it, but
        // before it unregistered itself from AGAS. The locality is still
        // listed by AGAS, but its endpoints are gone from this locality.
        hpx::error_code ec;
        auto const endpoints = hpx::naming::get_agas_client().resolve_locality(
            broken.get_gid(), ec);
        HPX_TEST(!ec);
        HPX_TEST(endpoints && !endpoints->empty());
        if (endpoints && !endpoints->empty())
        {
            hpx::applier::get_applier()
                .get_parcel_handler()
                .remove_from_connection_cache(broken.get_gid(), *endpoints);
        }
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("launch,l", value<std::string>(),
        "the process that will be launched and which connects back");

    // A worker that did not shut down leaves this test hanging, so fail
    // through the watchdog rather than waiting for the CTest timeout.
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(30));
        std::cerr << "partial_disconnect_shutdown_all: timed out\n";
        std::_Exit(1);
    }).detach();

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);

    bool marker_exists = false;
    for (int i = 0; i != 200; ++i)
    {
        std::ifstream marker(marker_path);
        if (marker.good())
        {
            marker_exists = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    HPX_TEST_MSG(marker_exists, "the healthy worker did not shut down");

    std::error_code ec;
    fs::remove(marker_path, ec);
    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
