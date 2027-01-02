//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::finalize() runs termination detection twice: once before the shutdown
// functions run, and once more afterwards, to wait for the work they started.
// Localities may come and go in between, so the second round has to ask the
// localities that exist by then, and the shutdown of all localities as well.
//
// Two worker localities are launched (see force_disconnect_worker.cpp). A
// pre-shutdown function of this locality, which runs between the two rounds,
// disconnects the first one. The second round, the remaining shutdown
// functions and the shutdown of the localities must then leave the first
// worker out: before, they used the localities that existed when the first
// round began, and the token sent to the worker that was gone failed with an
// unknown locality, which aborted the shutdown.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstdint>
#include <iostream>
#include <string>
#include <unordered_set>
#include <utility>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

namespace {

    // Set by the pre-shutdown function once it disconnected the first
    // worker, and whether that succeeded.
    std::atomic<bool> pre_shutdown_ran{false};
    std::atomic<bool> disconnected{false};

    // Launches a worker and returns it together with the locality it
    // registered as.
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
        return std::make_pair(HPX_MOVE(worker), new_locality);
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    fs::path exe = hpx::util::find_prefix();
    exe /= "bin";
    exe /= "force_disconnect_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    auto [gone_worker, gone] = launch_worker(exe, 1);
    auto [staying_worker, staying] = launch_worker(exe, 2);

    if (gone && staying)
    {
        // Runs between the two rounds of termination detection: the first
        // worker goes away. hpx::force_disconnect() returns once the worker
        // was removed from AGAS, i.e. once the second round no longer finds
        // it. Only the id is captured, the pre-shutdown functions run after
        // hpx_main returned.
        hpx::register_pre_shutdown_function([gone = gone] {
            hpx::error_code ec(hpx::throwmode::lightweight);
            disconnected = hpx::force_disconnect(gone, ec) == 0 && !ec;
            pre_shutdown_ran = true;
        });
    }

    std::cout << "shutting down" << std::endl;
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

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);

    HPX_TEST(pre_shutdown_ran.load());
    HPX_TEST(disconnected.load());

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
