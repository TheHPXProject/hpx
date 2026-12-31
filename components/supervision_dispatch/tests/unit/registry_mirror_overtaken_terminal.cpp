//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A terminal event of a peer that overtakes an earlier event of the peer on
// its way to the registry that mirrors it must still be mirrored, before the
// registry removes the peer. The events a locality publishes with the
// asynchronous publish_event() are delivered in the background, and the ones
// it publishes synchronously aren't ordered against them: a locality that
// publishes running without waiting and completed right after it may have its
// completed delivered first. The mirrored state is still at started then,
// which can't go to completed directly; the registry fills in the running the
// peer evidently went through, so that the mirrored state ends terminal, as
// the tombstone the removal of the peer leaves behind.
//
// Locality 0 drives the test and supervises locality 1. An observer on
// locality 0 ("blocker") watches the state of locality 1 and is registered
// before the registry of locality 0 joins locality 1, so it is notified
// before the registry's observer, on the same locality. It doesn't return
// from the running of the new epoch locality 1 opens before it is released,
// which holds that running back from the registry, while the completed that
// follows goes through.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

using hpx::supervision::event;

namespace {

    // For the locality that starts first, short: the other one hasn't
    // registered its registry yet, discovery waits for it until this ran out.
    constexpr std::chrono::milliseconds discovery_timeout{500};

    // generous, for loaded CI machines
    constexpr std::chrono::seconds test_timeout{10};

    // the registry of locality 1, see init_here()
    hpx::supervision::registry& peer_registry()
    {
        static hpx::supervision::registry registry;
        return registry;
    }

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

    // Used on locality 0 only. The blocker doesn't return from the running
    // of blocked_epoch before it is released. The flags and the epoch
    // publish no other data, relaxed accesses suffice (the epoch is written
    // before the event of that epoch is published).
    std::atomic<std::uint64_t> blocked_epoch{0};
    std::atomic<bool> blocker_stuck{false};
    std::atomic<bool> blocker_released{false};
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Actions run on locality 1

void init_here()
{
    peer_registry() =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
}
HPX_PLAIN_ACTION(init_here, init_here_action)

// Stops the heartbeat of this locality, so that it doesn't publish a running
// of its own into the sequence below. (The failure-detection timeout is long,
// see CMakeLists.txt: the silence doesn't get it fenced during the test.)
void suspend_heartbeat_here()
{
    hpx::supervision::testing::suspend_heartbeat_for_testing();
}
HPX_PLAIN_ACTION(suspend_heartbeat_here, suspend_heartbeat_here_action)

// The current epoch of this locality.
std::uint64_t epoch_here()
{
    return hpx::supervision::query_state(hpx::find_here()).epoch;
}
HPX_PLAIN_ACTION(epoch_here, epoch_here_action)

// Opens the given epoch of this locality, waiting for its observers.
void start_epoch_here(std::uint64_t const epoch)
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::publish_event(
        hpx::launch::sync, here, here, event::started, epoch);
}
HPX_PLAIN_ACTION(start_epoch_here, start_epoch_here_action)

// Publishes running in the given epoch without waiting for the observers:
// returns once the event is recorded, it is delivered in the background.
void run_async_here(std::uint64_t const epoch)
{
    hpx::supervision::publish_event(
        hpx::find_here(), hpx::find_here(), event::running, epoch)
        .get();
}
HPX_PLAIN_ACTION(run_async_here, run_async_here_action)

// Publishes the given event synchronously, waiting for the observers.
void publish_sync_here(event const ev, std::uint64_t const epoch)
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::publish_event(hpx::launch::sync, here, here, ev, epoch);
}
HPX_PLAIN_ACTION(publish_sync_here, publish_sync_here_action)

void finalize_here()
{
    hpx::supervision::finalize();
    peer_registry() = hpx::supervision::registry();
}
HPX_PLAIN_ACTION(finalize_here, finalize_here_action)

///////////////////////////////////////////////////////////////////////////////
// The state this locality mirrors for peer.
hpx::supervision::lifecycle_state mirrored_state(hpx::id_type const& peer)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    return hpx::supervision::query_state(peer, ec);
}

void test_overtaken_terminal_is_mirrored(hpx::id_type const& peer)
{
    // The peer starts first: this locality isn't registered yet, so the peer
    // doesn't join it.
    init_here_action()(peer);
    suspend_heartbeat_here_action()(peer);
    std::uint64_t const epoch = epoch_here_action()(peer) + 1;
    blocked_epoch.store(epoch, std::memory_order_relaxed);

    // The blocker watches the peer's own state, before the registry of this
    // locality does.
    hpx::id_type const blocker = hpx::supervision::register_observer(
        hpx::launch::sync, peer, peer,
        [](hpx::supervision::lifecycle_event_notification const& n) {
            if (n.event == event::running &&
                n.epoch == blocked_epoch.load(std::memory_order_relaxed))
            {
                blocker_stuck.store(true, std::memory_order_relaxed);
                wait_until(
                    [] {
                        return blocker_released.load(std::memory_order_relaxed);
                    },
                    std::chrono::seconds(120));
            }
            return true;
        });

    // This locality supervises the peer: its discovery pass joins it. There
    // is only this one pass, so it gets the default timeout: a peer that is
    // slow to answer on a loaded machine must not be missed. The pass returns
    // as soon as the peer is joined.
    hpx::supervision::registry const local_registry =
        hpx::supervision::init(hpx::launch::sync);
    auto const lists_peer = [&] {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const peers = local_registry.snapshot_peers(hpx::launch::sync, ec);
        return !ec && std::ranges::any_of(peers, [&](auto const& p) {
            return p.peer_locality == peer;
        });
    };
    HPX_TEST(wait_until(lists_peer));
    HPX_TEST(wait_until(
        [&] { return mirrored_state(peer).last_event == event::running; }));

    // The peer opens a new epoch, which is mirrored here.
    start_epoch_here_action()(peer, epoch);
    HPX_TEST(wait_until([&] {
        auto const state = mirrored_state(peer);
        return state.epoch == epoch && state.last_event == event::started;
    }));

    // Its running, published in the background, gets stuck at the blocker,
    // ahead of the registry.
    run_async_here_action()(peer, epoch);
    HPX_TEST(wait_until(
        [] { return blocker_stuck.load(std::memory_order_relaxed); }));

    // Its completed overtakes it. Once the peer's publication returned, the
    // registry mirrored it.
    publish_sync_here_action()(peer, event::completed, epoch);
    {
        auto const state = mirrored_state(peer);
        HPX_TEST_EQ(state.epoch, epoch);
        HPX_TEST(state.last_event == event::completed);
    }

    // The peer is removed, and the terminal state stays behind.
    HPX_TEST(wait_until([&] { return !lists_peer(); }));
    {
        auto const state = mirrored_state(peer);
        HPX_TEST_EQ(state.epoch, epoch);
        HPX_TEST(state.last_event == event::completed);
    }

    blocker_released.store(true, std::memory_order_relaxed);
    hpx::supervision::unregister_observer(hpx::launch::sync, peer, blocker);

    // The peer runs again in a newer epoch to leave from there (finalize()
    // reports its leave in its current epoch).
    publish_sync_here_action()(peer, event::started, epoch + 1);
    publish_sync_here_action()(peer, event::running, epoch + 1);

    hpx::supervision::finalize();
    finalize_here_action()(peer);
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_overtaken_terminal_is_mirrored(peers.front());
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
