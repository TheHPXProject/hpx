//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A probe of failure detection that never finishes must not stop the
// detection for the other peers. Two worker localities are launched and
// joined. An observer on this locality blocks once it is told that the first
// worker failed, so fencing the first worker (which publishes that failure
// here) never finishes once that worker crashed. The second worker crashes
// afterwards, and still has to be fenced: a sweep waits for its probes for a
// limited time only, and the peer whose probe is stuck is skipped until it
// has finished. The first worker is evicted from the registry all the same:
// its fence latched, only what follows the fence doesn't finish.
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

    // Flags between the blocking observer and the test, they publish no
    // other data, so relaxed accesses are enough.
    std::atomic<bool> observer_blocked{false};
    std::atomic<bool> observer_released{false};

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

        // Blocks once told that the first worker failed: fencing it publishes
        // that failure here, and waits for this observer.
        hpx::id_type const observer = hpx::supervision::register_observer(
            stuck, [](hpx::supervision::lifecycle_event_notification const& n) {
                if (n.event == hpx::supervision::event::failed)
                {
                    observer_blocked.store(true, std::memory_order_relaxed);
                    while (!observer_released.load(std::memory_order_relaxed))
                    {
                        hpx::this_thread::sleep_for(
                            std::chrono::milliseconds(10));
                    }
                }
                return true;
            });

        // the first worker is fenced, and the fence doesn't finish
        hpx::post<crash_action>(stuck);
        HPX_TEST_EQ(stuck_worker.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST(wait_until(
            [] { return observer_blocked.load(std::memory_order_relaxed); }));

        // Shutting down would wait for the crashed worker otherwise. Do it
        // now, while the other worker is still alive: hpx::force_disconnect()
        // tells all other localities to drop the disconnected one and waits
        // for each of them to answer, a dead one never does. This completes
        // the calls still waiting for the worker, it doesn't release the
        // observer blocking its fence.
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::force_disconnect(stuck, ec);
            HPX_TEST(!ec);
        }

        // The fence of the first worker latched, only the observer it runs
        // doesn't finish. Failure detection evicts the worker all the same,
        // although its probe is still running, so the registry doesn't list
        // it anymore.
        HPX_TEST(is_fenced(stuck));
        HPX_TEST(wait_until([&] { return !is_listed(stuck); }));
        HPX_TEST(!observer_released.load(std::memory_order_relaxed));

        // the other worker is fenced although that fence is stuck
        hpx::post<crash_action>(other);
        HPX_TEST_EQ(other_worker.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST(wait_until([&] { return is_fenced(other); }));

        // Disconnect the other worker as well before unregistering the
        // observer below: removing the last observer of a target notifies
        // the activity observers, among them the one the other worker's
        // registry installed here, and that notification would wait for the
        // dead worker's reply.
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::force_disconnect(other, ec);
            HPX_TEST(!ec);
        }

        observer_released.store(true, std::memory_order_relaxed);

        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::supervision::unregister_observer(observer, ec);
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

    // release the observer in any case, the fence of the first worker would
    // keep the runtime from stopping otherwise
    observer_released.store(true, std::memory_order_relaxed);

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
