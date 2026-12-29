//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A probe of failure detection that never finishes must not stop the
// detection for the other peers. Two worker localities are launched and
// joined. The first worker crashes, and its probe is blocked (with a testing
// hook). The second worker crashes afterwards, and still has to be fenced: a
// sweep waits for its probes for a limited time only, and the peer whose probe
// is stuck is skipped until it has finished. Once the first worker is fenced,
// it is evicted although its probe is still running.
//
// The workers are separate processes (see
// failure_detection_lost_results_worker.cpp, whose actions this test shares)
// launched with process::launch_connecting_locality().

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

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

namespace {

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{60};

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

    // Flags between the blocked probe and the test, they publish no other
    // data, so relaxed accesses are enough.
    std::atomic<bool> probe_blocked{false};
    std::atomic<bool> probe_released{false};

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

    // Whether the registry of this locality still lists the given peer.
    bool is_listed(hpx::id_type const& locality)
    {
        auto const peers = hpx::supervision::testing::local_snapshot_peers();
        return std::ranges::any_of(peers,
            [&](auto const& peer) { return peer.peer_locality == locality; });
    }

    void test_stuck_probe(hpx::supervision::registry const& handle,
        process::child& stuck_worker, hpx::id_type const& stuck,
        process::child& other_worker, hpx::id_type const& other)
    {
        for (hpx::id_type const& target : {stuck, other})
        {
            HPX_TEST(wait_until([&] {
                return hpx::async<worker_is_supervised_action>(target).get();
            }));
        }

        // join both
        HPX_TEST(wait_until([&] {
            auto const peers =
                hpx::supervision::discover_and_join(handle, test_deadline);
            return std::ranges::count_if(peers, [&](auto const& peer) {
                return peer.locality == stuck || peer.locality == other;
            }) == 2;
        }));

        // the first worker crashes, and its probe doesn't finish
        hpx::supervision::testing::set_silence_probe_hook_for_testing(
            [stuck](hpx::id_type const& probed) {
                if (probed == stuck)
                {
                    probe_blocked.store(true, std::memory_order_relaxed);
                    while (!probe_released.load(std::memory_order_relaxed))
                    {
                        hpx::this_thread::sleep_for(
                            std::chrono::milliseconds(10));
                    }
                }
            });

        hpx::post<crash_action>(stuck);
        HPX_TEST_EQ(stuck_worker.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST(wait_until(
            [] { return probe_blocked.load(std::memory_order_relaxed); }));

        // Shutting down would wait for the crashed worker otherwise. Do it
        // now, while the other worker is still alive: hpx::force_disconnect()
        // tells all other localities to drop the disconnected one and waits
        // for each of them to answer, a dead one never does. This completes
        // the calls still waiting for the worker, it doesn't release the
        // probe.
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::force_disconnect(stuck, ec);
            HPX_TEST(!ec);
        }

        // the other worker is fenced although that probe is stuck
        hpx::post<crash_action>(other);
        HPX_TEST_EQ(other_worker.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST(wait_until([&] { return is_fenced(other); }));
        HPX_TEST(!is_fenced(stuck));

        // see above
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::force_disconnect(other, ec);
            HPX_TEST(!ec);
        }

        // The first worker is evicted once it is fenced, its probe doesn't
        // have to finish for that. The probe can't fence it while it is
        // blocked, so do it here.
        HPX_TEST(is_listed(stuck));
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const state = hpx::supervision::query_state(stuck, ec);
            HPX_TEST(!ec);

            auto const result = hpx::supervision::publish_event(
                hpx::launch::sync, hpx::find_here(), stuck,
                hpx::supervision::event::failed, state.epoch, ec);
            HPX_TEST(!ec);
            HPX_TEST(result == hpx::supervision::publish_result::applied);
        }
        HPX_TEST(wait_until([&] { return !is_listed(stuck); }));
        HPX_TEST(is_fenced(stuck));

        probe_released.store(true, std::memory_order_relaxed);

        hpx::supervision::testing::set_silence_probe_hook_for_testing({});
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    hpx::get_config().tolerate_node_faults(true);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);
    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync);

    std::string const exe = vm["launch"].as<std::string>();
    auto [stuck_worker, stuck] = launch_worker(exe, 1);
    auto [other_worker, other] = launch_worker(exe, 2);

    if (stuck && other)
    {
        test_stuck_probe(handle, stuck_worker, stuck, other_worker, other);
    }

    // in any case, a blocked probe would keep the runtime from stopping
    probe_released.store(true, std::memory_order_relaxed);

    // Shutting down would wait for the crashed localities otherwise. Both
    // workers were disconnected already if the test got that far, doing it
    // again just reports an error.
    for (hpx::id_type const& locality : {stuck, other})
    {
        if (locality)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::force_disconnect(locality, ec);
        }
    }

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
