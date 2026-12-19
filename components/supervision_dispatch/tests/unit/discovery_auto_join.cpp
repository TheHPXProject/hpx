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
//   - registry::when_joined() becomes ready exactly when a worker was joined
//     automatically, before or after it is called, with the join epoch the
//     registry recorded.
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

    // The join epoch this locality's supervision runtime recorded for the
    // given locality, which has to be joined.
    std::uint64_t join_epoch_of(hpx::id_type const& locality)
    {
        for (auto const& peer :
            hpx::supervision::testing::local_snapshot_peers())
        {
            if (peer.peer_locality == locality)
            {
                return peer.join_epoch;
            }
        }
        HPX_TEST(false);
        return 0;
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

        // Asked after the join, when_joined() answers at once, with the join
        // epoch the registry recorded.
        {
            hpx::supervision::joined_peer const joined =
                registry.when_joined(hpx::launch::sync, first.locality);
            HPX_TEST_EQ(joined.target, first.locality);
            HPX_TEST_EQ(joined.join_epoch, join_epoch_of(first.locality));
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

        // Asked before the join, when_joined() waits for it.
        hpx::future<hpx::supervision::joined_peer> second_joined =
            registry.when_joined(second.locality);

        hpx::this_thread::sleep_for(std::chrono::seconds(1));
        HPX_TEST(!is_joined(second.locality));
        HPX_TEST(!second_joined.is_ready());
        HPX_TEST(
            !hpx::async<worker_is_supervised_action>(second.locality).get());

        // ... and it is joined right after its init()
        hpx::async<start_supervision_action>(second.locality).get();
        HPX_TEST(wait_until([&] {
            return hpx::async<worker_is_supervised_action>(second.locality)
                .get();
        }));
        HPX_TEST(wait_until([&] { return is_joined(second.locality); }));
        HPX_TEST(hpx::async<worker_peers_action>(second.locality).get() ==
            std::vector<std::uint32_t>{0});

        // ... and when_joined() answers once it was joined
        HPX_TEST(
            second_joined.wait_for(test_deadline) == hpx::future_status::ready);
        {
            hpx::supervision::joined_peer const joined = second_joined.get();
            HPX_TEST_EQ(joined.target, second.locality);
            HPX_TEST_EQ(joined.join_epoch, join_epoch_of(second.locality));
        }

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

        // when_joined() waits for it in vain
        hpx::future<hpx::supervision::joined_peer> third_joined =
            registry.when_joined(third.locality);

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
        HPX_TEST(!third_joined.is_ready());

        // when_joined() takes only localities
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            registry.when_joined(hpx::launch::sync, registry.get_id(), ec);
            HPX_TEST(ec.value() == static_cast<int>(hpx::error::bad_parameter));
        }

        // let the workers go
        for (worker* w : {&first, &second, &third})
        {
            hpx::async<leave_action>(w->locality).get();
            HPX_TEST_EQ(w->child.wait_for_exit(hpx::launch::sync), 0);
        }

        // both reported their departure, and were evicted
        HPX_TEST(wait_until([&] {
            return !is_joined(first.locality) && !is_joined(second.locality);
        }));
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
