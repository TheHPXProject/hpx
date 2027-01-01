//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality must be able to leave (hpx::supervision::finalize()) in bounded
// time even if an observer of the state it mirrors for a peer is stuck with
// a mirrored change of that state. The registry passes the changes it
// mirrors on to the observers of the mirrored state without waiting for
// them, so the mirroring of the change is done although the observer never
// returns, and the leave, which waits for the mirrorings in flight before it
// removes the peer, isn't held up by it.
//
// Locality 0 drives the test, supervises locality 1, and leaves. A "hub" on
// locality 0 observes the state locality 0 mirrors for locality 1, and gets
// stuck with the change the peer publishes (running -> suspending). The
// failure-detection timeout is short (see CMakeLists.txt), so that the
// heartbeat interval, and with it the longest wait of finalize(), is short.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/async_local.hpp>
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

    // The heartbeat interval: a fourth of the failure-detection timeout set
    // in CMakeLists.txt (2000 ms).
    constexpr std::chrono::milliseconds heartbeat_interval{500};

    // How long finalize() may take: one heartbeat interval for the observers
    // of this locality, plus generous room for leaving its peers and
    // stopping its loops on a loaded machine.
    constexpr std::chrono::milliseconds finalize_limit =
        heartbeat_interval + std::chrono::seconds(4);

    // The stuck observer is released after this, so that a finalize() that
    // waits for it still ends, and the test fails instead of hanging. Well
    // beyond finalize_limit.
    constexpr std::chrono::seconds release_after{15};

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

    // Used on locality 0 only. The callback of the hub returns right away
    // for every event but suspending, for which it doesn't return before it
    // is released. The flags publish no other data, relaxed accesses
    // suffice.
    std::atomic<bool> hub_stuck{false};
    std::atomic<bool> hub_released{false};
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Actions run on locality 1

void init_here()
{
    peer_registry() =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
}
HPX_PLAIN_ACTION(init_here, init_here_action)

// Publishes suspending for this locality in its current epoch: a change of
// its state, which the supervising locality mirrors.
void suspend_here()
{
    hpx::id_type const here = hpx::find_here();
    auto const state = hpx::supervision::query_state(here);
    hpx::supervision::publish_event(here, event::suspending, state.epoch);
}
HPX_PLAIN_ACTION(suspend_here, suspend_here_action)

void finalize_here()
{
    hpx::supervision::finalize();
    peer_registry() = hpx::supervision::registry();
}
HPX_PLAIN_ACTION(finalize_here, finalize_here_action)

///////////////////////////////////////////////////////////////////////////////
void test_leave_with_stuck_mirror_observer(hpx::id_type const& peer)
{
    // The peer starts first: this locality isn't registered yet, so the peer
    // doesn't join it.
    init_here_action()(peer);

    // This locality supervises the peer: its discovery pass joins it. No
    // further join() here: it would add a reference to that join, and
    // finalize() would release only its own one then, instead of the last
    // one, whose release removes the peer after waiting for the mirrorings
    // in flight (what this test is about). There is only this one pass, so
    // it gets the default timeout: a peer that is slow to answer on a loaded
    // machine must not be missed. The pass returns as soon as the peer is
    // joined.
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

    // The peer's state has been mirrored here (its heartbeat runs).
    HPX_TEST(wait_until([&] {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(peer, ec);
        return !ec && state.last_event == event::running;
    }));

    // The hub watches the peer through the state mirrored here, and gets
    // stuck with its next change.
    hpx::id_type const hub_handle = hpx::supervision::register_observer(
        peer, [](hpx::supervision::lifecycle_event_notification const& n) {
            if (n.event == event::suspending)
            {
                hub_stuck.store(true, std::memory_order_relaxed);
                while (!hub_released.load(std::memory_order_relaxed))
                {
                    hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            }
            return true;
        });

    // Releases the hub at the latest after release_after, see there.
    hpx::future<void> releaser = hpx::async([] {
        auto const deadline = std::chrono::steady_clock::now() + release_after;
        while (!hub_released.load(std::memory_order_relaxed) &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        hub_released.store(true, std::memory_order_relaxed);
    });

    // The peer changes its state, the change is mirrored here, and the hub
    // is stuck with it. That the hub got stuck tells that the change was
    // mirrored; the mirrored state isn't checked, a heartbeat of the peer may
    // have restored running already.
    suspend_here_action()(peer);
    HPX_TEST(
        wait_until([] { return hub_stuck.load(std::memory_order_relaxed); }));

    // This locality leaves in bounded time, although the hub doesn't return.
    auto const start = std::chrono::steady_clock::now();
    hpx::supervision::finalize();
    auto const elapsed = std::chrono::steady_clock::now() - start;
    HPX_TEST_LT(
        std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count(),
        static_cast<std::int64_t>(finalize_limit.count()));
    HPX_TEST(!hub_released.load(std::memory_order_relaxed));

    // The peer was removed from the registry of this locality. (The registry
    // retained here is asked: testing::local_snapshot_peers() returns
    // nothing once this locality left, whether the peer was removed or not.)
    // lists_peer() is false also when the snapshot fails, so the snapshot is
    // checked here first.
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const peers = local_registry.snapshot_peers(hpx::launch::sync, ec);
        HPX_TEST(!ec);
        HPX_TEST(std::ranges::none_of(
            peers, [&](auto const& p) { return p.peer_locality == peer; }));
    }

    hub_released.store(true, std::memory_order_relaxed);
    releaser.get();

    // The removal of the peer dropped the state mirrored for it (it wasn't
    // terminal), and the hub's registration with it: the handle may not be
    // known anymore.
    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::supervision::unregister_observer(hub_handle, ec);

    finalize_here_action()(peer);
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_leave_with_stuck_mirror_observer(peers.front());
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
