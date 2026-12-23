//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// One slow or dead locality must not delay discovery:
//   - discover_and_join() joins every peer as soon as its own registry name
//     resolved: a locality that never registers its registry holds the call
//     itself until its timeout, but not the join (and so the supervision) of
//     the others;
//   - a locality known to be lost (its local supervision state latched
//     event::failed) is skipped by the discovery passes, which return right
//     away instead of waiting for a registry name that never comes again.
//
// The workers are launched with process::launch_connecting_locality(), see
// discovery_worker.cpp: two that take part in supervision, one of which
// crashes later, and one that never calls init().

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "discovery_worker_actions.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace process = hpx::components::process;

namespace {

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{60};

    // when the test started, for progress() below
    std::chrono::steady_clock::time_point const test_start =
        std::chrono::steady_clock::now();

    // Writes a line that says how far the test got, with the seconds since it
    // started (the workers write lines of their own, see
    // discovery_worker.cpp). The test has hung in CI now and then, on all
    // platforms, without any check failing, and not where it could be
    // watched: ctest shows the output of a test that timed out, and these
    // lines tell where it waited.
    template <typename... Ts>
    void progress(char const* what, Ts const&... ts)
    {
        hpx::util::format_to(std::cerr, "discovery_lost_locality: {:.1f} s: ",
            std::chrono::duration<double>(
                std::chrono::steady_clock::now() - test_start)
                .count());
        hpx::util::format_to(std::cerr, what, ts...) << std::endl;
    }

    // The timeout of the discovery passes below. A pass waiting for a
    // registry name that never comes takes (half of) all of it, one that
    // doesn't takes a small fraction of it.
    constexpr std::chrono::seconds discovery_timeout{20};

    // What "a small fraction" means above: far below half of
    // discovery_timeout, far above what a pass needs on a loaded machine.
    constexpr std::chrono::seconds quick{5};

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

    template <typename Peers>
    bool contains(Peers const& peers, hpx::id_type const& locality)
    {
        return std::ranges::any_of(peers, [&](auto const& peer) {
            if constexpr (requires { peer.peer_locality; })
            {
                return peer.peer_locality == locality;
            }
            else if constexpr (requires { peer.locality; })
            {
                return peer.locality == locality;
            }
            else
            {
                return peer == locality;
            }
        });
    }

    struct worker
    {
        process::child child;
        hpx::id_type locality;
    };

    // Launches a worker locality with the given options and returns it
    // together with its locality id.
    worker launch_worker(std::string const& exe, std::uint64_t const spawn_id,
        std::vector<std::string> const& options)
    {
        std::vector<hpx::id_type> const before = hpx::find_remote_localities();

        std::vector<std::string> args{"--hpx:threads=2"};
        args.insert(args.end(), options.begin(), options.end());

        progress("launching worker {}", spawn_id);
        worker w{process::launch_connecting_locality(exe, args, {}, spawn_id),
            hpx::invalid_id};
        w.child.wait();
        HPX_TEST(w.child);

        // the new locality is the one that wasn't there before
        for (hpx::id_type const& locality : hpx::find_remote_localities())
        {
            if (std::ranges::find(before, locality) == before.end())
            {
                w.locality = locality;
            }
        }
        HPX_TEST_NEQ(w.locality, hpx::invalid_id);
        if (w.locality == hpx::invalid_id)
        {
            progress("worker {} didn't join", spawn_id);
        }
        else
        {
            progress("worker {} is locality {}", spawn_id,
                hpx::naming::get_locality_id_from_id(w.locality));
        }
        return w;
    }

    // A locality that never registers its registry doesn't delay the join of
    // the others.
    void test_slow_locality(hpx::id_type const& alive, hpx::id_type const& slow)
    {
        // A registry of its own, which hasn't joined anybody yet (the one of
        // init() joined the workers already, joining them again would
        // return right away).
        hpx::supervision::registry local_registry(hpx::find_here());

        auto const start = std::chrono::steady_clock::now();
        hpx::future<std::vector<hpx::supervision::discovered_peer>> pass =
            hpx::async([&] {
                return hpx::supervision::discover_and_join(local_registry,
                    hpx::supervision::discovery_policy::only({alive, slow}),
                    discovery_timeout);
            });

        // The live worker is joined long before the pass gives up on the
        // slow one.
        HPX_TEST(wait_until([&] {
            return contains(
                local_registry.snapshot_peers(hpx::launch::sync), alive);
        }));
        auto const join_time = std::chrono::steady_clock::now() - start;
        progress("slow locality: the live worker was joined after {:.1f} s",
            std::chrono::duration<double>(join_time).count());
        HPX_TEST(join_time < quick);
        HPX_TEST(!pass.is_ready());

        // The pass itself reports the live worker only.
        auto const joined = pass.get();
        progress("slow locality: the discovery pass returned");
        HPX_TEST_EQ(joined.size(), static_cast<std::size_t>(1));
        HPX_TEST(contains(joined, alive));
        HPX_TEST(!contains(joined, slow));
        HPX_TEST(
            !contains(local_registry.snapshot_peers(hpx::launch::sync), slow));
    }

    // A locality known to be lost is skipped.
    void test_lost_locality(hpx::supervision::registry const& handle,
        worker& lost, hpx::id_type const& alive)
    {
        progress("lost locality: crashing the worker");
        hpx::post<crash_action>(lost.locality);
        HPX_TEST_EQ(lost.child.wait_for_exit(hpx::launch::sync), 0);
        progress("lost locality: the worker has exited");

        // Failure detection fences the lost worker.
        HPX_TEST(wait_until([&] {
            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const state = hpx::supervision::query_state(lost.locality, ec);
            return !ec && state.last_event == hpx::supervision::event::failed;
        }));
        progress("lost locality: the worker is fenced");

        // The fence removes the registry name of the lost worker once none
        // of the requests unregistering the observers on its locality was
        // answered, which happens asynchronously (see registry::evict_peer).
        // Only a locality whose state latched event::failed and whose name
        // is gone is known to be lost.
        HPX_TEST(wait_until([&] {
            hpx::error_code ec(hpx::throwmode::lightweight);
            return !hpx::agas::resolve_name(hpx::launch::sync,
                hpx::supervision::registry_name(
                    hpx::naming::get_locality_id_from_id(lost.locality)),
                ec);
        }));
        progress("lost locality: its registry name is gone");

        // The policies don't select it anymore.
        hpx::supervision::discovery_policy const both =
            hpx::supervision::discovery_policy::only({lost.locality, alive});
        HPX_TEST(both.candidates() == std::vector<hpx::id_type>{alive});
        HPX_TEST(
            !contains(hpx::supervision::discovery_policy::all().candidates(),
                lost.locality));

        // The discovery passes return right away, with the live worker.
        auto start = std::chrono::steady_clock::now();
        auto const peers =
            hpx::supervision::discover_peers(both, discovery_timeout);
        HPX_TEST(std::chrono::steady_clock::now() - start < quick);
        HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
        HPX_TEST(contains(peers, alive));

        start = std::chrono::steady_clock::now();
        auto const joined = hpx::supervision::discover_and_join(
            handle, both, discovery_timeout);
        HPX_TEST(std::chrono::steady_clock::now() - start < quick);
        HPX_TEST_EQ(joined.size(), static_cast<std::size_t>(1));
        HPX_TEST(contains(joined, alive));
        progress("lost locality: the discovery passes returned");
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    hpx::get_config().tolerate_node_faults(true);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);

    // The workers launched below are joined automatically.
    hpx::supervision::registry const handle = hpx::supervision::init(
        hpx::launch::sync, hpx::supervision::init_params{.auto_join = true});
    progress("supervision is initialized");

    std::string const exe = vm["launch"].as<std::string>();
    worker lost = launch_worker(exe, 1, {"--discovery=root"});
    worker alive = launch_worker(exe, 2, {"--discovery=root"});
    worker slow = launch_worker(exe, 3, {"--init=never"});

    if (lost.locality && alive.locality && slow.locality)
    {
        HPX_TEST(wait_until([&] {
            auto const peers =
                hpx::supervision::testing::local_snapshot_peers();
            return contains(peers, lost.locality) &&
                contains(peers, alive.locality);
        }));
        progress("the workers are joined");

        test_slow_locality(alive.locality, slow.locality);
        test_lost_locality(handle, lost, alive.locality);

        // shutting down would wait for the crashed locality otherwise
        HPX_TEST_EQ(hpx::force_disconnect(lost.locality), 0);
        progress("the lost worker is disconnected");
    }

    // let the other workers go
    for (worker* w : {&alive, &slow})
    {
        if (w->locality)
        {
            auto const id = hpx::naming::get_locality_id_from_id(w->locality);
            hpx::async<leave_action>(w->locality).get();
            progress("locality {} was told to leave", id);
            HPX_TEST_EQ(w->child.wait_for_exit(hpx::launch::sync), 0);
            progress("locality {} has exited", id);
        }
    }

    hpx::supervision::finalize();
    progress("supervision is finalized");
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
    progress("the runtime has stopped");
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
