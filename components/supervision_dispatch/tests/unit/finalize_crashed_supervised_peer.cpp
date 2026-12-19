//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A graceful hpx::finalize() has to complete with a live connected worker
// locality and another worker locality that crashed, was fenced by failure
// detection, and was disconnected with hpx::force_disconnect(), all while
// supervision runs on every locality. Every locality that is gone has to count
// as gone in every step of shutting down, and supervision must not keep the
// live worker from shutting down although its application never calls
// hpx::supervision::finalize().
//
// Two worker localities are launched (see
// failure_detection_lost_results_worker.cpp, whose actions this test shares).
// Both take part in supervision. The first one crashes, the second one stays
// alive and is shut down together with this locality. With --no-crash, both
// stay alive (see CMakeLists.txt, test finalize_supervised_peers).

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "failure_detection_lost_results_actions.hpp"

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <unordered_set>
#include <utility>

namespace process = hpx::components::process;

namespace {

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{60};

    // Shutting down takes a few seconds.
    constexpr std::chrono::seconds shutdown_deadline{60};

    template <typename F>
    bool wait_until(F&& f)
    {
        auto const deadline = std::chrono::steady_clock::now() + test_deadline;
        while (!f())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return false;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return true;
    }

    // Launches a worker and returns it together with the locality it
    // registered as.
    std::pair<process::child, hpx::id_type> launch_worker(
        std::string const& exe, std::uint64_t const spawn_id)
    {
        std::unordered_set<hpx::id_type> before;
        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            before.insert(id);
        }

        process::child worker = process::launch_connecting_locality(
            exe, {"--hpx:threads=1"}, {}, spawn_id);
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

    bool is_fenced(hpx::id_type const& locality)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(locality, ec);
        return !ec && state.last_event == hpx::supervision::event::failed;
    }
}    // namespace

// See main(): the time hpx::finalize() was called.
std::chrono::steady_clock::time_point finalize_time;

int hpx_main(hpx::program_options::variables_map& vm)
{
    hpx::get_config().tolerate_node_faults(true);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync);

    std::string const exe = vm["launch"].as<std::string>();
    auto [dead_worker, dead] = launch_worker(exe, 1);

    // stays alive until this locality shuts down
    [[maybe_unused]] auto [live_worker, live] = launch_worker(exe, 2);

    if (dead && live)
    {
        HPX_TEST(wait_until([&] {
            return hpx::async<worker_is_supervised_action>(dead).get() &&
                hpx::async<worker_is_supervised_action>(live).get();
        }));

        // supervise both workers
        hpx::supervision::discover_and_join(handle, test_deadline);

        if (!vm.count("no-crash"))
        {
            // The first worker crashes, and failure detection fences it.
            hpx::post<crash_action>(dead);
            HPX_TEST_EQ(dead_worker.wait_for_exit(hpx::launch::sync), 0);
            HPX_TEST(wait_until([&] { return is_fenced(dead); }));

            // It is disconnected while the second worker is still alive.
            hpx::error_code ec(hpx::throwmode::lightweight);
            HPX_TEST_EQ(hpx::force_disconnect(dead, ec), 0);
            HPX_TEST(!ec);
        }
    }

    hpx::supervision::finalize();

    // The live worker is shut down together with this locality.
    std::cout << "shutting down" << std::endl;
    finalize_time = std::chrono::steady_clock::now();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("launch,l", value<std::string>()->required(),
        "the process that will be launched and which connects back")(
        "no-crash", "both workers stay alive until this locality shuts down");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};

    // hpx::finalize() only flags the runtime to stop, shutting down happens
    // until hpx::init() returns. A shutdown that hangs makes the test time
    // out (see CMakeLists.txt), a slow one fails the check below.
    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);

    auto const shutdown_time = std::chrono::steady_clock::now() - finalize_time;
    std::cout << "shutting down took "
              << std::chrono::duration_cast<std::chrono::milliseconds>(
                     shutdown_time)
                     .count()
              << " ms" << std::endl;
    HPX_TEST(shutdown_time < shutdown_deadline);

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
