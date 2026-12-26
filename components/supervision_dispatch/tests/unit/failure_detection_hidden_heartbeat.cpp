//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A suspicion must not hide a heartbeat from failure detection. The probe
// that checks whether a peer stayed silent compares the sequence number of
// the state mirrored for the peer with the one it started from. A suspicion
// (event::losing_locality, see failure_detection_suspicion.cpp) advances that
// number as well, so the probe must not take an advance for silence just
// because a suspicion came last: a heartbeat may have come before it.
//
// Here the peer sends one heartbeat right before a probe looks, and is
// suspected again before the probe looks (the probe hook waits for that).
// The probe has to count the heartbeat as a sign of life: the peer is fenced
// only after it was silent for the full detection time from then on, not by
// that probe's remaining grace windows.
//
// Locality 0 drives the test and supervises locality 1, whose heartbeat is
// stopped to make it silent. The failure-detection timeout is set in
// CMakeLists.txt (4000 ms): the heartbeat interval is 1 s, a peer is
// suspected after about 2 s of silence, a probe waits 4 s and then checks
// three more times in about 4 s.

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

#include <atomic>
#include <chrono>
#include <cstddef>
#include <vector>

using hpx::supervision::event;

namespace {

    // short: the other locality may not have registered its registry yet,
    // discovery waits for it until this ran out
    constexpr std::chrono::milliseconds discovery_timeout{500};

    // generous, for loaded CI machines
    constexpr std::chrono::seconds test_timeout{10};

    // The first probe after the heartbeat stopped may start only after a
    // whole sweep (4 s) plus the wait of the probe (4 s), and the hook then
    // waits for the suspicion (2 s).
    constexpr std::chrono::seconds hook_timeout{30};

    // After the hook returned, a probe that takes the heartbeat for silence
    // fences the peer after its three grace windows, about 4 s. A probe that
    // counts the heartbeat ends, and the next one fences the peer at the
    // earliest after waiting 4 s and checking for about 4 s more. In between.
    constexpr std::chrono::seconds no_fence_window{6};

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

    // Set by the probe hook (on locality 0), read by the test. The hook runs
    // once (fired), and reports whether the heartbeat and the suspicion were
    // mirrored (heartbeat_seen, suspicion_seen) before it returned (done).
    // done is released after the other flags are written, and acquired before
    // they are read.
    std::atomic<bool> fired{false};
    std::atomic<bool> heartbeat_seen{false};
    std::atomic<bool> suspicion_seen{false};
    std::atomic<bool> done{false};
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Actions run on locality 1

void init_here()
{
    peer_registry() =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
}
HPX_PLAIN_ACTION(init_here, init_here_action)

// Stops the heartbeat of this locality: it falls silent while it stays
// joined, as if it had crashed.
void suspend_heartbeat_here()
{
    hpx::supervision::testing::suspend_heartbeat_for_testing();
}
HPX_PLAIN_ACTION(suspend_heartbeat_here, suspend_heartbeat_here_action)

// Publishes running for this locality in its current epoch, as its heartbeat
// would.
void heartbeat_here()
{
    hpx::id_type const here = hpx::find_here();
    auto const state = hpx::supervision::query_state(here);
    hpx::supervision::publish_event(here, event::running, state.epoch);
}
HPX_PLAIN_ACTION(heartbeat_here, heartbeat_here_action)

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

// Run by the first probe of peer after the hook was installed, right before
// it reads the mirrored state: the peer sends one heartbeat, and is suspected
// again (it stays silent otherwise) before the probe goes on.
void heartbeat_then_suspicion(
    hpx::id_type const& peer, hpx::id_type const& probed)
{
    if (probed != peer || fired.exchange(true, std::memory_order_relaxed))
    {
        return;
    }

    auto const before = mirrored_state(peer).event_sequence_number;
    heartbeat_here_action()(peer);
    heartbeat_seen.store(wait_until([&] {
        auto const state = mirrored_state(peer);
        return state.event_sequence_number > before &&
            state.last_event == event::running;
    }),
        std::memory_order_relaxed);

    // two heartbeat intervals after the heartbeat
    suspicion_seen.store(wait_until([&] {
        return mirrored_state(peer).last_event == event::losing_locality;
    }),
        std::memory_order_relaxed);

    done.store(true, std::memory_order_release);
}

void test_suspicion_does_not_hide_heartbeat(hpx::id_type const& peer)
{
    // The peer starts first: this locality isn't registered yet, so the peer
    // doesn't join it.
    init_here_action()(peer);

    // This locality supervises the peer: its discovery pass joins it, the
    // explicit join makes sure (it returns the existing entry otherwise).
    hpx::supervision::registry const local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    hpx::supervision::joined_peer const joined =
        local_registry.join(hpx::launch::sync, peer);
    HPX_TEST_EQ(joined.target, peer);

    HPX_TEST(wait_until(
        [&] { return mirrored_state(peer).last_event == event::running; }));

    // The peer falls silent; the next probe of it gets a heartbeat followed by
    // a suspicion right before it looks.
    suspend_heartbeat_here_action()(peer);
    hpx::supervision::testing::set_silence_probe_hook_for_testing(
        [peer](hpx::id_type const& probed) {
            heartbeat_then_suspicion(peer, probed);
        });

    HPX_TEST(wait_until(
        [] { return done.load(std::memory_order_acquire); }, hook_timeout));
    HPX_TEST(heartbeat_seen.load(std::memory_order_relaxed));
    HPX_TEST(suspicion_seen.load(std::memory_order_relaxed));

    // The probe counted the heartbeat: not fenced by its grace windows.
    HPX_TEST(!wait_until(
        [&] { return mirrored_state(peer).last_event == event::failed; },
        no_fence_window));

    // Still silent: fenced by a later probe.
    HPX_TEST(wait_until(
        [&] { return mirrored_state(peer).last_event == event::failed; },
        std::chrono::seconds(20)));

    hpx::supervision::testing::set_silence_probe_hook_for_testing({});

    // The fence records failed before it tells the parcel layer that the peer
    // is lost, which abandons the calls to the peer still in flight then: this
    // call may be one of them, if it starts in between. Its outcome doesn't
    // matter here, the peer leaves with the runtime in any case.
    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::async<finalize_here_action>(peer).get(ec);
    hpx::supervision::finalize();
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_suspicion_does_not_hide_heartbeat(peers.front());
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
