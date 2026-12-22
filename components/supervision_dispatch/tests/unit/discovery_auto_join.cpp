//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Localities started while the application runs are joined by a locality
// whose init() was asked to (init_params::auto_join), without that locality
// waiting for their registry names itself:
//   - a worker that calls init() right after connecting, discovering only
//     locality 0, is joined by locality 0, and joins only locality 0;
//   - a worker that calls init() only later is not joined before, and is
//     joined right after;
//   - a worker that discovers nobody announces itself to nobody, and so is
//     not joined;
//   - the joined workers are not fenced meanwhile, their heartbeats keep
//     them alive;
//   - a join() of a worker that is joined automatically, before, while or
//     after that join, returns the same entry and its join epoch;
//   - an announcement that names another registry than the current one of
//     this locality (one that was on its way while an earlier cycle ended)
//     is not followed by a join, one that names the current one is;
//   - finalize() leaves the joins of its cycle, and only those: a worker
//     the test joined as well stays joined until the test leaves it.
//
// The workers are launched with process::launch_connecting_locality(), see
// discovery_worker.cpp.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include "discovery_worker_actions.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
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

    // Whether this locality's supervision runtime joined the given locality.
    bool is_joined(hpx::id_type const& locality)
    {
        return std::ranges::any_of(
            hpx::supervision::testing::local_snapshot_peers(),
            [&](auto const& peer) { return peer.peer_locality == locality; });
    }

    // The join epoch, and the number of entries, this locality's supervision
    // runtime has for the given locality.
    std::pair<std::uint64_t, std::size_t> joined_entries(
        hpx::id_type const& locality)
    {
        std::uint64_t join_epoch = 0;
        std::size_t entries = 0;
        for (auto const& peer :
            hpx::supervision::testing::local_snapshot_peers())
        {
            if (peer.peer_locality == locality)
            {
                join_epoch = peer.join_epoch;
                ++entries;
            }
        }
        return {join_epoch, entries};
    }

    // Whether the given registry holds an entry for the given locality. Asks
    // the registry itself, which still answers after finalize() (unlike
    // is_joined(), whose supervision runtime is gone then).
    bool in_registry(hpx::supervision::registry const& registry,
        hpx::id_type const& locality)
    {
        return std::ranges::any_of(registry.snapshot_peers(hpx::launch::sync),
            [&](auto const& peer) { return peer.peer_locality == locality; });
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
        return w;
    }

    void test_auto_join(
        hpx::supervision::registry const& registry, std::string const& exe)
    {
        // Joins the worker once its init() registered its registry. It
        // discovers only locality 0, so its init() doesn't wait for the
        // registry of any other worker.
        worker first = launch_worker(exe, 1, {"--discovery=root"});
        if (!first.locality)
        {
            return;
        }

        HPX_TEST(wait_until([&] {
            return hpx::async<worker_is_supervised_action>(first.locality)
                .get();
        }));
        HPX_TEST(wait_until([&] { return is_joined(first.locality); }));
        HPX_TEST(hpx::async<worker_peers_action>(first.locality).get() ==
            std::vector<std::uint32_t>{0});

        // A join() of a worker that was joined automatically doesn't join it
        // again: it returns that join, with its join epoch, and shares its
        // entry. It holds a reference of its own, which finalize() doesn't
        // release, see below.
        hpx::supervision::joined_peer const joined_first =
            registry.join(hpx::launch::sync, first.locality);
        {
            auto const [join_epoch, entries] = joined_entries(first.locality);
            HPX_TEST_EQ(joined_first.target, first.locality);
            HPX_TEST_EQ(joined_first.join_epoch, join_epoch);
            HPX_TEST_EQ(entries, static_cast<std::size_t>(1));
        }

        // A worker that runs init() only later: it doesn't announce itself
        // until then, so it isn't joined before (wait a bit, a join would
        // take a few milliseconds).
        worker second =
            launch_worker(exe, 2, {"--discovery=root", "--init=later"});
        if (!second.locality)
        {
            return;
        }

        hpx::this_thread::sleep_for(std::chrono::seconds(1));
        HPX_TEST(!is_joined(second.locality));
        HPX_TEST(
            !hpx::async<worker_is_supervised_action>(second.locality).get());

        // ... and it is joined right after its init(). A join() right after
        // the init() may come before the automatic join, or while it is in
        // progress, or after it: either way, both end up with the same
        // entry, and the join() returns its join epoch.
        hpx::async<start_supervision_action>(second.locality).get();
        HPX_TEST(wait_until([&] {
            return hpx::async<worker_is_supervised_action>(second.locality)
                .get();
        }));
        hpx::supervision::joined_peer const joined_second =
            registry.join(hpx::launch::sync, second.locality);
        {
            HPX_TEST(wait_until([&] { return is_joined(second.locality); }));
            auto const [join_epoch, entries] = joined_entries(second.locality);
            HPX_TEST_EQ(joined_second.join_epoch, join_epoch);
            HPX_TEST_EQ(entries, static_cast<std::size_t>(1));
        }
        HPX_TEST(hpx::async<worker_peers_action>(second.locality).get() ==
            std::vector<std::uint32_t>{0});

        // The first worker discovered only locality 0, and doesn't join
        // workers automatically.
        HPX_TEST(hpx::async<worker_peers_action>(first.locality).get() ==
            std::vector<std::uint32_t>{0});

        // A worker that discovers nobody doesn't announce itself to locality
        // 0, so it isn't joined.
        worker third = launch_worker(exe, 3, {"--discovery=none"});
        if (!third.locality)
        {
            return;
        }
        HPX_TEST(wait_until([&] {
            return hpx::async<worker_is_supervised_action>(third.locality)
                .get();
        }));
        HPX_TEST(hpx::async<worker_peers_action>(third.locality).get().empty());

        // Neither of the first two workers is fenced while it is alive: wait
        // for a few failure detection windows, both stay joined and
        // admitted. The third one is still not joined.
        hpx::this_thread::sleep_for(3 * test_poll_timeout);
        for (worker const* w : {&first, &second})
        {
            HPX_TEST(is_joined(w->locality));
            auto const state = hpx::supervision::query_state(w->locality);
            HPX_TEST(!hpx::supervision::is_terminal(state.last_event));
        }
        HPX_TEST(!is_joined(third.locality));

        // An announcement of the third worker that names another registry
        // than the current one of this locality, as one sent to an earlier
        // cycle would, is dropped (wait a bit, a join would take a few
        // milliseconds). Any id but the one of this locality's registry
        // will do, here the worker's locality.
        hpx::supervision::testing::announce_for_testing(
            hpx::find_here(), third.locality, third.locality.get_gid());
        hpx::this_thread::sleep_for(std::chrono::seconds(1));
        HPX_TEST(!is_joined(third.locality));

        // ... one that names it is followed by a join
        hpx::supervision::testing::announce_for_testing(
            hpx::find_here(), third.locality, registry.get_id().get_gid());
        HPX_TEST(wait_until([&] { return is_joined(third.locality); }));

        // Leaving its join of the second worker releases only the test's
        // reference: the automatic join still holds the entry.
        registry.leave(second.locality, joined_second).get();
        HPX_TEST(is_joined(second.locality));

        // finalize() leaves the joins of its cycle while the workers are still
        // alive: the second worker, which only the automatic join holds now,
        // is left (not waited for by finalize()). The first one stays, the
        // test's join still holds it.
        hpx::supervision::finalize();
        HPX_TEST(wait_until(
            [&] { return !in_registry(registry, second.locality); }));
        HPX_TEST(in_registry(registry, first.locality));

        // ... until the test leaves it as well
        registry.leave(first.locality, joined_first).get();
        HPX_TEST(!in_registry(registry, first.locality));

        // let the workers go
        for (worker* w : {&first, &second, &third})
        {
            hpx::async<leave_action>(w->locality).get();
            HPX_TEST_EQ(w->child.wait_for_exit(hpx::launch::sync), 0);
        }
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);

    // There is no other locality yet, so there is nothing to discover. The
    // workers launched below are joined automatically.
    hpx::supervision::registry const handle = hpx::supervision::init(
        hpx::launch::sync, hpx::supervision::init_params{.auto_join = true});
    HPX_TEST(handle);

    test_auto_join(handle, vm["launch"].as<std::string>());

    // a no-op if test_auto_join() got as far as its own finalize()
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
