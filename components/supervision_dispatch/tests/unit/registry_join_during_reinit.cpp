//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Two registries on one locality share the state they mirror for a peer (the
// shadow). A second registry that joins the peer while the end of the peer's
// previous epoch is still being delivered to the first one must not mirror
// the peer's new epoch before that end: the end would arrive outdated then,
// and the observers of the shadow would never learn that the peer left
// normally.
//
// Locality 0 drives the test, locality 1 is the peer:
//
//   1. an observer on locality 0 that watches the peer directly is
//      registered first, then registry R1 on locality 0 joins the peer, and a
//      "hub" on locality 0 watches the shadow;
//   2. the peer leaves (finalize()): its completed (epoch E) reaches the
//      observer, which gets stuck with it; R1's mirroring of it waits behind
//      the observer (the observers on one locality are notified one after
//      the other);
//   3. the peer initializes again, epoch E + 1;
//   4. registry R2 on locality 0 joins the peer: the peer's manager sends it
//      the peer's current state (of E + 1);
//   5. the observer is released.
//
// The hub has to get completed (E). Without ordering the initial
// notification of step 4 behind the delivery of step 2, R2 mirrored E + 1
// first, and completed (E) arrived outdated.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/supervision_dispatch.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

using hpx::supervision::event;
using hpx::supervision::lifecycle_event_notification;

namespace {

    // short: the other locality may not have registered its registry yet,
    // discovery waits for it until this ran out
    constexpr std::chrono::milliseconds discovery_timeout{500};

    // generous, for loaded CI machines
    constexpr std::chrono::seconds test_timeout{10};

    // Waits until pred() returns true, or until timeout passed. Returns
    // pred().
    template <typename Pred>
    bool wait_until(Pred&& pred,
        std::chrono::steady_clock::duration const timeout = test_timeout)
    {
        auto const deadline = std::chrono::steady_clock::now() + timeout;
        while (!pred())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                return pred();
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    // the registry of locality 1, see init_here()
    hpx::supervision::registry& peer_registry()
    {
        static hpx::supervision::registry registry;
        return registry;
    }

    // Used on locality 0 only. The observer of step 1 doesn't return for
    // completed of stuck_epoch before it is released. hub_completed is set
    // once the hub got completed of stuck_epoch. The flags publish no other
    // data, relaxed accesses suffice.
    std::atomic<std::uint64_t> stuck_epoch{0};
    std::atomic<bool> stuck{false};
    std::atomic<bool> released{false};
    std::atomic<bool> hub_completed{false};
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Actions run on locality 1
void init_here()
{
    peer_registry() =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
}
HPX_PLAIN_ACTION(init_here, init_here_action)

void finalize_here()
{
    hpx::supervision::finalize();
    peer_registry() = hpx::supervision::registry();
}
HPX_PLAIN_ACTION(finalize_here, finalize_here_action)

///////////////////////////////////////////////////////////////////////////////
void test_join_during_reinit(hpx::id_type const& peer)
{
    hpx::id_type const here = hpx::find_here();

    init_here_action()(peer);
    std::uint64_t const epoch =
        hpx::supervision::query_state(hpx::launch::sync, peer, peer).epoch;
    stuck_epoch.store(epoch, std::memory_order_relaxed);

    // 1. The observer that gets stuck, registered with the peer before R1
    // joins it, so that it is notified before R1's mirroring on this
    // locality.
    hpx::id_type const stuck_handle = hpx::supervision::register_observer(
        hpx::launch::sync, peer, peer,
        [](lifecycle_event_notification const& n) {
            if (n.event == event::completed &&
                n.epoch == stuck_epoch.load(std::memory_order_relaxed))
            {
                stuck.store(true, std::memory_order_relaxed);
                wait_until(
                    [] { return released.load(std::memory_order_relaxed); },
                    std::chrono::seconds(120));
            }
            return true;
        },
        std::nullopt);

    // No supervision::init() on this locality: its failure detection must
    // not fence the peer while it re-initializes. The registries join the
    // peer explicitly.
    hpx::supervision::registry const first(here);
    first.join(hpx::launch::sync, peer);

    // The peer's state has been mirrored here (its heartbeat runs).
    HPX_TEST(wait_until([&] {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(peer, ec);
        return !ec && state.last_event == event::running &&
            state.epoch == epoch;
    }));

    // The hub watches the shadow.
    hpx::id_type const hub_handle = hpx::supervision::register_observer(
        peer, [](lifecycle_event_notification const& n) {
            if (n.event == event::completed &&
                n.epoch == stuck_epoch.load(std::memory_order_relaxed))
            {
                hub_completed.store(true, std::memory_order_relaxed);
            }
            return true;
        });

    // 2. the peer leaves, its end is stuck with the observer here
    finalize_here_action()(peer);
    HPX_TEST(wait_until([] { return stuck.load(std::memory_order_relaxed); }));

    // 3. and starts again
    init_here_action()(peer);
    HPX_TEST_LT(epoch,
        hpx::supervision::query_state(hpx::launch::sync, peer, peer).epoch);

    // 4. a second registry joins it
    hpx::supervision::registry const second(here);
    second.join(hpx::launch::sync, peer);

    // Give the initial notification of that join time to arrive, so that a
    // test without the fix fails reliably instead of only by chance.
    hpx::this_thread::sleep_for(std::chrono::milliseconds(500));

    // 5.
    released.store(true, std::memory_order_relaxed);

    HPX_TEST(wait_until(
        [] { return hub_completed.load(std::memory_order_relaxed); }));

    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::supervision::unregister_observer(hub_handle, ec);
    hpx::supervision::unregister_observer(
        hpx::launch::sync, peer, stuck_handle, ec);
    finalize_here_action()(peer);
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST(!peers.empty());
    if (!peers.empty())
    {
        test_join_during_reinit(peers.front());
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#else

int main()
{
    return 0;
}

#endif
