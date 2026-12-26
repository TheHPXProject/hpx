//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A parcelport that loses its connection to a locality tells failure
// detection (parcelset::detail::locality_suspected). The probe of that
// locality then doesn't wait for a terminal event first: it looks at once
// whether the locality is silent, for the same grace period as otherwise.
//
//  1. A hint for a worker that runs doesn't fence it: its heartbeats go on.
//  2. A worker that crashes, followed by a hint, is fenced within one
//     failure-detection timeout (plus some slack) of the hint. Without the
//     hint it takes between one and two: a probe that has just started
//     waits a whole timeout for a terminal event before the grace period.
//
// The host's timeout is longer than the worker's (whose heartbeat is sent
// every fourth of it), so that the two cases are far apart.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "failure_detection_lost_results_actions.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>

namespace process = hpx::components::process;

namespace {

    // the host's failure-detection timeout
    constexpr std::chrono::milliseconds host_timeout{6000};

    // what the fence may take beyond one timeout after the hint: the grace
    // windows' own checks, and loaded CI machines
    constexpr std::chrono::milliseconds slack{1500};

    template <typename F>
    bool wait_until(F&& f, std::chrono::milliseconds const within)
    {
        auto const deadline = std::chrono::steady_clock::now() + within;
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
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    hpx::get_config().tolerate_node_faults(true);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        host_timeout);
    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync);

    process::child worker = process::launch_connecting_locality(
        vm["launch"].as<std::string>(), {"--hpx:threads=1"}, {}, 1);
    worker.wait();
    HPX_TEST(worker);

    auto const remote_localities = hpx::find_remote_localities();
    HPX_TEST_EQ(remote_localities.size(), static_cast<std::size_t>(1));
    if (remote_localities.size() != 1)
    {
        hpx::supervision::finalize();
        return hpx::finalize();
    }
    hpx::id_type const target = remote_localities.front();
    std::uint32_t const target_id =
        hpx::naming::get_locality_id_from_id(target);

    HPX_TEST(wait_until(
        [&] { return hpx::async<worker_is_supervised_action>(target).get(); },
        std::chrono::seconds(60)));
    auto const peers =
        hpx::supervision::discover_and_join(handle, std::chrono::seconds(60));
    auto const peer = std::ranges::find(
        peers, target, &hpx::supervision::discovered_peer::locality);
    HPX_TEST(peer != peers.end());
    if (peer == peers.end())
    {
        hpx::supervision::finalize();
        return hpx::finalize();
    }

    hpx::future<hpx::supervision::lifecycle_state> fenced =
        hpx::supervision::await_terminal(
            target, peer->join_epoch, std::chrono::hours(1));

    // 1. a hint for a worker that runs: it isn't fenced, it still answers
    hpx::parcelset::detail::locality_suspected(target_id);
    hpx::this_thread::sleep_for(2 * host_timeout + slack);
    HPX_TEST(!fenced.is_ready());
    HPX_TEST(hpx::async<worker_is_supervised_action>(target).get());

    // 2. it crashes, and is suspected right after: fenced within one timeout
    // of the hint, and some slack
    hpx::post<crash_action>(target);
    HPX_TEST_EQ(worker.wait_for_exit(hpx::launch::sync), 0);
    auto const hinted = std::chrono::steady_clock::now();
    hpx::parcelset::detail::locality_suspected(target_id);
    bool const in_time =
        fenced.wait_for(host_timeout + slack) == hpx::future_status::ready;
    auto const took = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - hinted);
    std::cout << "fenced " << (in_time ? "" : "not ") << "within "
              << took.count() << " ms of the hint (timeout "
              << host_timeout.count() << " ms)" << std::endl;
    HPX_TEST(in_time);

    // shutting down would wait for the crashed locality otherwise
    HPX_TEST_EQ(hpx::force_disconnect(target), 0);

    hpx::supervision::finalize();
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc("Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()("launch,l", value<std::string>()->required(),
        "the process that will be launched and which connects back");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
