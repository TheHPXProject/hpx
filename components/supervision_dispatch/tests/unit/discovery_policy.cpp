//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks every discovery_policy (all, none, only) with the discovery passes
// (discover_peers(), discover_and_join()) and with init(init_params). Runs
// on two localities, both of which run every step (SPMD), synchronized by
// barriers.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

    // Long enough to absorb AGAS/peer-startup jitter across two localities
    // booting concurrently; short enough to keep the test fast.
    constexpr std::chrono::milliseconds test_discovery_timeout{5000};

    std::uint32_t locality_id_of(hpx::id_type const& locality)
    {
        return hpx::naming::get_locality_id_from_id(locality);
    }

    // The one other locality of this two-locality test.
    hpx::id_type other_locality()
    {
        std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
        HPX_TEST_EQ(remote.size(), static_cast<std::size_t>(1));
        return remote.empty() ? hpx::invalid_id : remote.front();
    }

    // The ids of the localities this locality's supervision runtime joined.
    std::vector<std::uint32_t> joined_locality_ids()
    {
        std::vector<std::uint32_t> ids;
        for (auto const& peer :
            hpx::supervision::testing::local_snapshot_peers())
        {
            ids.push_back(locality_id_of(peer.peer_locality));
        }
        std::ranges::sort(ids);
        return ids;
    }
}    // namespace

// ============================================================================
// Test Cases
// ============================================================================

// discovery_policy itself: the default and all() select every remote
// locality, none() nothing, and only() the given localities, without this
// locality and duplicates, sorted by locality id.
void test_policy_candidates()
{
    using hpx::supervision::discovery_mode;
    using hpx::supervision::discovery_policy;

    hpx::id_type const here = hpx::find_here();
    hpx::id_type const other = other_locality();

    HPX_TEST(hpx::supervision::init_params().discovery.mode() ==
        discovery_mode::all);
    HPX_TEST(discovery_policy::all().mode() == discovery_mode::all);
    HPX_TEST(discovery_policy::none().mode() == discovery_mode::none);

    std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
    HPX_TEST(hpx::supervision::init_params().discovery.candidates() == remote);
    HPX_TEST(discovery_policy::all().candidates() == remote);
    HPX_TEST(discovery_policy::none().candidates().empty());

    // An empty braced list is a (zero) timeout, not a policy: this call
    // isn't ambiguous (a policy has no default constructor), and it gives up
    // at once.
    HPX_TEST(hpx::supervision::discover_peers({}).size() <= remote.size());

    discovery_policy const only_other =
        discovery_policy::only({other, here, other});
    HPX_TEST(only_other.mode() == discovery_mode::only);
    HPX_TEST_EQ(only_other.localities().size(), static_cast<std::size_t>(3));
    HPX_TEST(only_other.candidates() == std::vector<hpx::id_type>{other});

    // this locality alone selects nothing, a registry doesn't join itself
    HPX_TEST(discovery_policy::only({here}).candidates().empty());
    HPX_TEST(discovery_policy::only({}).candidates().empty());
}

// The discovery passes follow the policy: none() looks at nothing (and
// returns right away), only() and all() find the other locality.
void test_discovery_passes()
{
    using hpx::supervision::discovery_policy;

    hpx::id_type const other = other_locality();

    hpx::supervision::registry local_registry(hpx::find_here());
    HPX_TEST(local_registry.register_name(hpx::launch::sync));

    auto at_exit = hpx::experimental::scope_exit([&]() noexcept {
        hpx::error_code ec(hpx::throwmode::lightweight);
        local_registry.unregister_name(hpx::launch::sync, ec);
    });

    // both registries are registered from here on
    hpx::distributed::barrier::synchronize();

    // none: nothing to wait for, so even a long timeout returns right away
    {
        auto const start = std::chrono::steady_clock::now();
        HPX_TEST(hpx::supervision::discover_peers(
            discovery_policy::none(), std::chrono::seconds(30))
                .empty());
        HPX_TEST(hpx::supervision::discover_and_join(
            local_registry, discovery_policy::none(), std::chrono::seconds(30))
                .empty());
        HPX_TEST(
            std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
        HPX_TEST(local_registry.snapshot_peers(hpx::launch::sync).empty());
    }

    // only this locality: nothing either
    HPX_TEST(hpx::supervision::discover_peers(
        discovery_policy::only({hpx::find_here()}), test_discovery_timeout)
            .empty());

    // only the other locality
    {
        auto const peers = hpx::supervision::discover_peers(
            discovery_policy::only({other}), test_discovery_timeout);
        HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
        if (!peers.empty())
        {
            HPX_TEST_EQ(peers.front().locality, other);
            HPX_TEST_EQ(
                peers.front().join_epoch, hpx::supervision::unjoined_epoch);
        }

        auto const joined = hpx::supervision::discover_and_join(local_registry,
            discovery_policy::only({other}), test_discovery_timeout);
        HPX_TEST_EQ(joined.size(), static_cast<std::size_t>(1));
        if (!joined.empty())
        {
            HPX_TEST_EQ(joined.front().locality, other);
            HPX_TEST_NEQ(
                joined.front().join_epoch, hpx::supervision::unjoined_epoch);
        }

        auto const snapshot = local_registry.snapshot_peers(hpx::launch::sync);
        HPX_TEST_EQ(snapshot.size(), static_cast<std::size_t>(1));
        if (!snapshot.empty() && !joined.empty())
        {
            HPX_TEST_EQ(snapshot.front().peer_locality, other);
            HPX_TEST_EQ(snapshot.front().join_epoch, joined.front().join_epoch);
        }

        // all: the same peer, joined at the same epoch (idempotent)
        auto const joined_all = hpx::supervision::discover_and_join(
            local_registry, discovery_policy::all(), test_discovery_timeout);
        HPX_TEST_EQ(joined_all.size(), static_cast<std::size_t>(1));
        if (!joined_all.empty() && !joined.empty())
        {
            HPX_TEST_EQ(joined_all.front().locality, other);
            HPX_TEST_EQ(
                joined_all.front().join_epoch, joined.front().join_epoch);
        }
    }

    // keep both names registered until both localities are done
    hpx::distributed::barrier::synchronize();
}

// init() follows the policy of its parameters: none() joins nobody, only()
// joins the given locality.
void test_init_policies()
{
    using hpx::supervision::discovery_policy;

    hpx::id_type const other = other_locality();

    // none: init() joins nobody, and returns without waiting for anything
    {
        auto const start = std::chrono::steady_clock::now();
        hpx::supervision::registry const handle =
            hpx::supervision::init(hpx::launch::sync,
                {.discovery = discovery_policy::none(),
                    .discovery_timeout = std::chrono::seconds(30)});
        HPX_TEST(handle);
        HPX_TEST(
            std::chrono::steady_clock::now() - start < std::chrono::seconds(5));
        HPX_TEST(hpx::supervision::is_initialized());
        HPX_TEST(joined_locality_ids().empty());

        // both are initialized, neither joined the other
        hpx::distributed::barrier::synchronize();
        HPX_TEST(joined_locality_ids().empty());

        // both finalize before either starts the next cycle
        hpx::distributed::barrier::synchronize();
        hpx::supervision::finalize();
        HPX_TEST(!hpx::supervision::is_initialized());
        hpx::distributed::barrier::synchronize();
    }

    // only the other locality: init() joins it (its registry may be
    // registered only a bit later, init() waits for it)
    {
        hpx::supervision::registry const handle =
            hpx::supervision::init(hpx::launch::sync,
                {.discovery = discovery_policy::only({other}),
                    .discovery_timeout = test_discovery_timeout});
        HPX_TEST(handle);
        HPX_TEST(joined_locality_ids() ==
            std::vector<std::uint32_t>{locality_id_of(other)});

        // the asynchronous overload, called while active, hands back the
        // same registry and ignores its parameters
        hpx::supervision::registry const again =
            hpx::supervision::init(hpx::supervision::init_params{
                                       .discovery = discovery_policy::none()})
                .get();
        HPX_TEST_EQ(again.get_id(), handle.get_id());

        // keep both active until both checked their peers
        hpx::distributed::barrier::synchronize();
        hpx::supervision::finalize();
        hpx::distributed::barrier::synchronize();
    }
}

// ============================================================================
// Main Test Entry Point
// ============================================================================
int hpx_main()
{
    test_policy_candidates();
    test_discovery_passes();
    test_init_policies();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    int const result = hpx::init(argc, argv);

    // non-console localities may see the runtime being shutdown before they
    // call finalize, causing an error to be reported that can be ignored.
    HPX_TEST(result == 0 || result == -1);

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
