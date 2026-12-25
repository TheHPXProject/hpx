//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Acceptance check: fan_out_join() reactively joins every peer discovered by a
// prior discover_peers() call from a local registry, reusing registry::join()'s
// existing idempotency/reservation machinery without duplicating it. Run with
// two localities so that both sides fan out concurrently against each other:
// this exercises the "bidirectional join race" scenario that registry::join()'s
// reservation logic (see registry_join.cpp's
// test_registry_join_concurrent_race()) was designed to handle, now triggered
// via fan_out_join() on both localities instead of a single, explicit join()
// call. This test deliberately never exercises a composed discover_and_join()
// entry point (that is a separate, later task).

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <vector>

namespace {

    // Long enough to comfortably absorb AGAS/peer-startup jitter across two
    // localities booting concurrently; short enough to keep the test fast.
    constexpr std::chrono::milliseconds test_discovery_timeout{5000};
}    // namespace

// ============================================================================
// Test Cases
// ============================================================================

// Both localities register their registry names, discover each other, and fan
// out join() calls against every discovered peer. Since both localities run
// this identical sequence concurrently (SPMD), each side ends up joining the
// other's locality at roughly the same time - exercising the bidirectional join
// race - and must end up with exactly one shadow for the peer's locality,
// seeded with event::started. A second fan_out_join() call with the very same
// peer list must be idempotent, returning the same shadow ids rather than
// minting duplicates.
//
// The shadow has to read as started as soon as fan_out_join() returned, not
// only once the peer's initial notification has been mirrored here:
// register_observer() does not wait for that delivery. The test holds every
// notification this locality's registry receives until the state checks are
// done, so a join that relies on the mirroring fails them every time.
void test_fan_out_join_bidirectional()
{
    std::vector<hpx::id_type> const remote_localities =
        hpx::find_remote_localities();
    if (remote_localities.empty())
    {
        HPX_TEST(false);
        return;    // nothing to join without a second locality
    }

    hpx::supervision::registry local_registry(hpx::find_here());

    HPX_TEST(local_registry.register_name(hpx::launch::sync));

    auto at_exit = hpx::experimental::scope_exit([&]() noexcept {
        hpx::error_code ec(hpx::throwmode::lightweight);
        local_registry.unregister_name(hpx::launch::sync, ec);
    });

    std::vector<hpx::supervision::discovered_peer> const peers =
        hpx::supervision::discover_peers(test_discovery_timeout);

    HPX_TEST_EQ(peers.size(), remote_localities.size());

    // Bounded, so that a notification a join waits for cannot hold the test
    // forever. A hold that ends before the release lets the mirroring supply
    // the state the checks look at, so it fails the test. The hook runs on
    // other threads, possibly after this function returned: the flag is
    // shared with it.
    hpx::promise<void> release_mirroring;
    hpx::shared_future<void> mirroring_released =
        release_mirroring.get_future().share();
    auto const hold_timed_out = std::make_shared<std::atomic<bool>>(false);
    hpx::supervision::testing::set_lifecycle_observer_hook_for_testing(
        [mirroring_released, hold_timed_out] {
            if (mirroring_released.wait_for(std::chrono::seconds(5)) !=
                hpx::future_status::ready)
            {
                hold_timed_out->store(true);
            }
        });

    std::vector<hpx::supervision::discovered_peer> joined;
    {
        auto release = hpx::experimental::scope_exit([&]() noexcept {
            hpx::supervision::testing::set_lifecycle_observer_hook_for_testing(
                {});
            release_mirroring.set_value();
        });

        joined = hpx::supervision::fan_out_join(local_registry, peers);

        HPX_TEST_EQ(joined.size(), peers.size());
        for (hpx::supervision::discovered_peer const& peer : joined)
        {
            HPX_TEST_NEQ(peer.locality, hpx::invalid_id);

            auto const state = hpx::supervision::query_state(peer.locality);
            HPX_TEST(state.last_event == hpx::supervision::event::started);
        }
    }

    // A hold can only time out before the release above, so the flag is final
    // here.
    HPX_TEST(!hold_timed_out->load());

    hpx::distributed::barrier::synchronize();

    // Idempotency: fanning out against the very same peer list again must not
    // create duplicate shadows -- this is exactly the concern raised by two
    // localities concurrently fanning out against each other.
    std::vector<hpx::supervision::discovered_peer> const joined_again =
        hpx::supervision::fan_out_join(local_registry, peers);

    HPX_TEST_EQ(joined_again.size(), joined.size());
    if (joined_again.size() == joined.size())
    {
        for (std::size_t i = 0; i != joined.size(); ++i)
        {
            HPX_TEST_EQ(joined_again[i].locality, joined[i].locality);

            // A stable epoch proves the second pass reused the existing
            // registry entry rather than minting a duplicate.
            HPX_TEST_EQ(joined_again[i].join_epoch, joined[i].join_epoch);
        }
    }
}

// ============================================================================
// Main Test Entry Point
// ============================================================================
int hpx_main()
{
    test_fan_out_join_bidirectional();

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
