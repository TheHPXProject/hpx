//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A parcelport that loses its connection to a locality tells failure
// detection (parcelset::detail::locality_suspected). It suspects the locality
// at once (event::losing_locality on the state mirrored for it), and fences it
// if it is silent for one failure-detection timeout, without waiting another
// one for a terminal event first.
//
//  1. A hint for a worker that runs suspects it, but doesn't fence it: its
//     next heartbeat clears the suspicion (losing_locality -> running).
//  2. A worker that crashes, followed by a hint, is suspected again, and
//     fenced within one failure-detection timeout (plus some slack) of the
//     hint. Without the hint it takes more than two: the probe that runs at
//     the time of the crash has seen heartbeats, the next one waits a whole
//     timeout for a terminal event before the grace period.
//
// The host's timeout is longer than the worker's (whose heartbeat is sent
// every fourth of it), so that the two cases are far apart. For the same
// reason the worker is never suspected for missing two of the host's
// heartbeat intervals while it runs: any suspicion before the crash comes
// from the hint.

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
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

namespace process = hpx::components::process;
using hpx::supervision::event;

namespace {

    // the host's failure-detection timeout
    constexpr std::chrono::milliseconds host_timeout{6000};

    // what the fence may take beyond one timeout after the hint: the grace
    // windows' own checks, the loop that takes up the hint only every 200 ms,
    // and loaded CI machines
    constexpr std::chrono::milliseconds slack{2500};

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

    // The events an observer of the worker's state got, in the order it got
    // them.
    struct event_recorder
    {
        mutable hpx::spinlock mtx;
        std::vector<event> events;

        void record(hpx::supervision::lifecycle_event_notification const& n)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            events.push_back(n.event);
        }

        std::size_t count(event const ev) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return static_cast<std::size_t>(std::ranges::count(events, ev));
        }

        // The event got right after the last ev, or unknown.
        event after_last(event const ev) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            auto const it =
                std::ranges::find(events.rbegin(), events.rend(), ev);
            return it == events.rend() || it == events.rbegin() ?
                event::unknown :
                *std::prev(it);
        }
    };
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

    // a hub watching the worker through the state mirrored here
    event_recorder hub;
    hpx::id_type const hub_handle = hpx::supervision::register_observer(target,
        [&hub](hpx::supervision::lifecycle_event_notification const& n) {
            hub.record(n);
            return true;
        });

    // Only a peer whose mirrored state is running is suspected. The worker is
    // seen as started at first.
    auto const is_running = [&] {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(target, ec);
        return !ec && !state.ec && state.last_event == event::running;
    };
    HPX_TEST(wait_until(is_running, std::chrono::seconds(60)));

    // 1. a hint for a worker that runs: it is suspected, and its next
    // heartbeat clears that; it isn't fenced, it still answers.
    hpx::parcelset::detail::locality_suspected(target_id);
    HPX_TEST(wait_until(
        [&] { return hub.count(event::losing_locality) != 0; }, host_timeout));
    HPX_TEST(wait_until(
        [&] {
            return hub.after_last(event::losing_locality) == event::running;
        },
        host_timeout));
    hpx::this_thread::sleep_for(2 * host_timeout + slack);
    HPX_TEST(!fenced.is_ready());
    HPX_TEST(hpx::async<worker_is_supervised_action>(target).get());

    // 2. it crashes, and is suspected right after: fenced within one timeout
    // of the hint, and some slack. On a loaded machine it may have been
    // suspected more than once so far, as its heartbeats came late.
    HPX_TEST(wait_until(is_running, host_timeout));
    std::size_t const suspected_before = hub.count(event::losing_locality);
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

    // ... and it was suspected again before (the fence isn't ordered against
    // the suspicion's notification, which may come later)
    HPX_TEST(wait_until(
        [&] { return hub.count(event::losing_locality) > suspected_before; },
        slack));
    hpx::supervision::unregister_observer(hub_handle);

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
