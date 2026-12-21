//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::finalize() starts shutting down only once no locality has any work
// left: its termination detection passes a token around all localities, and
// a locality that is still busy keeps the detection going. This has to work
// as well once a locality has gone away and the locality ids are not
// contiguous anymore.
//
// Two worker localities are launched (see force_disconnect_worker.cpp), with
// the ids 1 and 2. The first one is disconnected, which leaves the ids 0 and
// 2. Then the second one is given work that answers this locality only after
// a while, and this locality calls hpx::finalize() right away. The answer has
// to arrive before the pre-shutdown functions run, as those run only after
// termination was detected. If the detection skipped locality 2, it would end
// right away, long before the answer arrives.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/include/process.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/futures.hpp>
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

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

// The action invoked on the worker, see force_disconnect_worker.cpp: returns
// the id of its locality after sleeping for the given time.
std::uint32_t sleep_locality(int const ms)
{
    hpx::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(sleep_locality, sleep_locality_action)

namespace {

    // How long the second worker works before it answers. Termination
    // detection takes milliseconds if it skips the worker.
    constexpr int work_ms = 3000;

    // Set once the answer of the second worker has arrived.
    std::atomic<bool> answered{false};

    // Whether the answer had arrived when the pre-shutdown functions ran,
    // i.e. once termination was detected.
    std::atomic<bool> answered_before_shutdown{false};
    std::atomic<bool> pre_shutdown_ran{false};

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
    auto [busy_worker, busy] = launch_worker(exe, 2);

    if (gone && busy)
    {
        // The test needs the second worker to have the higher id.
        HPX_TEST_LT(hpx::naming::get_locality_id_from_id(gone),
            hpx::naming::get_locality_id_from_id(busy));

        // The first worker goes away, which leaves a gap in the ids.
        HPX_TEST_EQ(hpx::force_disconnect(gone), 0);
        HPX_TEST_EQ(gone_worker.wait_for_exit(hpx::launch::sync), 0);

        // Runs once termination was detected.
        hpx::register_pre_shutdown_function([] {
            answered_before_shutdown = answered.load();
            pre_shutdown_ran = true;
        });

        // The second worker is busy for a while, then answers. The future
        // is not waited for: its continuation runs when the answer arrives,
        // also once the future was dropped.
        hpx::future<void> answer =
            hpx::async<sleep_locality_action>(busy, work_ms)
                .then(hpx::launch::sync,
                    [expected = hpx::naming::get_locality_id_from_id(busy)](
                        hpx::future<std::uint32_t> f) {
                        hpx::error_code ec(hpx::throwmode::lightweight);
                        std::uint32_t const id = f.get(ec);
                        HPX_TEST(!ec);
                        HPX_TEST_EQ(id, expected);
                        answered = true;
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
    HPX_TEST(answered_before_shutdown.load());

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
