//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The registry names of all localities are kept by locality 0 (see
// hpx::supervision::registry_name()). This test checks what that buys once a
// locality is lost:
//   - the lost locality's registry name is still resolvable here, and the
//     locality that evicts the lost peer removes it (the peer can't anymore);
//   - unregistering a name bound to a component of the lost locality returns
//     right away, and releasing the global reference it hands back (a credit
//     decrement sent to the lost locality) leaves no HPX thread behind that
//     waits for a reply;
//   - a peer this locality fenced while it is still alive is evicted as
//     well, but it keeps its registry name: it answers the eviction's
//     requests, so it is not lost, and other localities may still find it;
//   - discover_peers() skips the lost locality instead of waiting its whole
//     timeout for a name that will never be registered again, and still
//     finds the live peers, including the one fenced here while alive.
//
// Two worker localities are launched with
// process::launch_connecting_locality() (see
// failure_detection_lost_results_worker.cpp, whose actions this test shares).
// The first one crashes, the second one stays alive until the checks are
// done.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "failure_detection_lost_results_actions.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace process = hpx::components::process;

namespace {

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{60};

    // The timeout given to discover_peers() once the first worker is lost.
    // Waiting for the lost worker's name would take all of it, skipping the
    // worker takes a fraction of it.
    constexpr std::chrono::seconds discovery_timeout{30};

    // A name bound to a component on the first worker, registered by this
    // test in addition to the worker's own registry name, so that the test
    // can unregister it itself once the worker is lost. Like the registry
    // names it starts with "/0/", so locality 0 keeps it.
    std::string const test_name = "/0/registry_name_lost_locality/worker";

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

    // Whether the registry of this locality still lists the given peer.
    bool is_listed(hpx::id_type const& locality)
    {
        auto const peers = hpx::supervision::testing::local_snapshot_peers();
        return std::ranges::any_of(peers,
            [&](auto const& peer) { return peer.peer_locality == locality; });
    }

    std::string registry_name_of(hpx::id_type const& locality)
    {
        return hpx::supervision::registry_name(
            hpx::naming::get_locality_id_from_id(locality));
    }

    // Resolves a name; an invalid id means the name is not registered.
    hpx::id_type resolve(std::string const& name)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::id_type id = hpx::agas::resolve_name(hpx::launch::sync, name, ec);
        return ec ? hpx::invalid_id : id;
    }

    bool contains(std::vector<hpx::supervision::discovered_peer> const& peers,
        hpx::id_type const& locality)
    {
        return std::ranges::find(peers, locality,
                   &hpx::supervision::discovered_peer::locality) != peers.end();
    }

    void test_lost_locality(hpx::supervision::registry const& handle,
        process::child& lost_worker, hpx::id_type const& lost,
        hpx::id_type const& live)
    {
        HPX_TEST(wait_until([&] {
            return hpx::async<worker_is_supervised_action>(lost).get() &&
                hpx::async<worker_is_supervised_action>(live).get();
        }));

        // Join both workers, so failure detection here watches them.
        auto const peers =
            hpx::supervision::discover_and_join(handle, test_deadline);
        HPX_TEST(contains(peers, lost));
        HPX_TEST(contains(peers, live));

        // Both registry names resolve, to registries on the right localities.
        std::string const lost_name = registry_name_of(lost);
        {
            hpx::id_type const registry_id = resolve(lost_name);
            HPX_TEST(registry_id);
            HPX_TEST_EQ(hpx::naming::get_locality_from_id(registry_id), lost);

            // The second name for the lost worker's registry, see test_name.
            HPX_TEST(hpx::agas::register_name(
                hpx::launch::sync, test_name, registry_id));
        }
        {
            hpx::id_type const registry_id = resolve(registry_name_of(live));
            HPX_TEST(registry_id);
            HPX_TEST_EQ(hpx::naming::get_locality_from_id(registry_id), live);
        }

        hpx::post<crash_action>(lost);
        HPX_TEST_EQ(lost_worker.wait_for_exit(hpx::launch::sync), 0);

        // Failure detection fences the lost worker, and the eviction that
        // follows removes its registry name. Resolving the name only talks to
        // this locality, the lost worker is not involved.
        HPX_TEST(wait_until([&] { return is_fenced(lost); }));
        HPX_TEST(wait_until([&] { return !resolve(lost_name); }));

        // The name registered by this test still resolves to the registry
        // on the lost worker.
        HPX_TEST(resolve(test_name));

        // Unregistering a name bound to a component on the lost locality only
        // talks to locality 0, so it returns right away. Releasing the id it
        // hands back sends a credit decrement to the lost locality, which
        // must not leave a thread behind that waits for a reply.
        std::int64_t const suspended_before = hpx::threads::get_thread_count(
            hpx::threads::thread_schedule_state::suspended);
        {
            auto const start = std::chrono::steady_clock::now();
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::id_type const id =
                hpx::agas::unregister_name(hpx::launch::sync, test_name, ec);
            HPX_TEST(!ec);
            HPX_TEST(id);
            HPX_TEST(std::chrono::steady_clock::now() - start <
                std::chrono::seconds(10));
        }

        // Send the cached credit decrements right away instead of whenever
        // the cache fills up. The non-blocking variant does not wait for
        // replies, just like the decrement itself.
        hpx::agas::garbage_collect_non_blocking();
        HPX_TEST(wait_until([&] {
            return hpx::threads::get_thread_count(
                       hpx::threads::thread_schedule_state::suspended) <=
                suspended_before;
        }));
        HPX_TEST(!resolve(test_name));

        // Fence the live worker here, as failure detection does for a peer
        // that stops answering for a while (the fence is local, the worker
        // doesn't know about it). Failure detection evicts it, but the
        // worker answers the requests that unregister the observers on its
        // locality, so its registry name is left alone.
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const state = hpx::supervision::query_state(live, ec);
            HPX_TEST(!ec);
            hpx::supervision::publish_event(
                live, hpx::supervision::event::failed, state.epoch, ec);
            HPX_TEST(!ec);
        }
        HPX_TEST(is_fenced(live));
        HPX_TEST(wait_until([&] { return !is_listed(live); }));

        // The replies of the live worker arrive within milliseconds, the name
        // would be removed right after them. Give that ample time, then check
        // that the name still resolves to the worker's registry.
        hpx::this_thread::sleep_for(std::chrono::seconds(2));
        {
            hpx::id_type const registry_id = resolve(registry_name_of(live));
            HPX_TEST(registry_id);
            HPX_TEST_EQ(hpx::naming::get_locality_from_id(registry_id), live);
        }

        // Discovery skips the lost worker rather than waiting for its name
        // until the timeout, and still finds the live one: it was fenced
        // here, but its name is registered.
        auto const start = std::chrono::steady_clock::now();
        auto const discovered =
            hpx::supervision::discover_peers(discovery_timeout);
        auto const elapsed = std::chrono::steady_clock::now() - start;

        HPX_TEST(!contains(discovered, lost));
        HPX_TEST(contains(discovered, live));
        HPX_TEST(elapsed < discovery_timeout / 2);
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
    auto [lost_worker, lost] = launch_worker(exe, 1);
    auto [live_worker, live] = launch_worker(exe, 2);

    if (lost && live)
    {
        test_lost_locality(handle, lost_worker, lost, live);
    }

    // Shutting down would wait for the crashed worker otherwise. Disconnect
    // it while the live worker is still alive: hpx::force_disconnect() tells
    // all other localities to drop the disconnected one and waits for each
    // of them to answer, a dead one never does.
    if (lost)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::force_disconnect(lost, ec);
    }

    // Then the live worker crashes as well and is disconnected the same way,
    // so that shutting down doesn't depend on either worker.
    if (live)
    {
        hpx::post<crash_action>(live);
        HPX_TEST_EQ(live_worker.wait_for_exit(hpx::launch::sync), 0);

        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::force_disconnect(live, ec);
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
