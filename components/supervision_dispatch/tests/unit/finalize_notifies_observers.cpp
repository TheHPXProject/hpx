//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality that leaves normally (hpx::supervision::finalize()) tells its
// observers with event::completed, and an observer that doesn't answer must
// not hold up the leave:
//   - finalize() waits for the observers of the leaving locality to get
//     completed at most one heartbeat interval, also if one of them never
//     returns from its callback;
//   - a peer that supervises the leaving locality latches completed in the
//     state it mirrors for it, stops probing it (the registry evicts it), and
//     passes the change on to the observers of that mirrored state (here a
//     "hub" on the supervising locality, which watches the leaving locality
//     only through that state).
//
// Locality 0 drives the test and supervises locality 1, which leaves. The
// stuck observer lives on locality 1: the observers on one locality are
// notified one after the other, so one on locality 0 would hold up the
// registry's observer next to it (in the background, not finalize()). The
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
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace {

    // short: the other locality may not have registered its registry yet,
    // discovery waits for it until this ran out
    constexpr std::chrono::milliseconds discovery_timeout{500};

    // The heartbeat interval: a fourth of the failure-detection timeout set
    // in CMakeLists.txt (2000 ms).
    constexpr std::chrono::milliseconds heartbeat_interval{500};

    // How long finalize() may take on the leaving locality: one heartbeat
    // interval for the observers, plus generous room for leaving its peers
    // and stopping its loops on a loaded machine. Without the time limit it
    // would wait for the stuck observer until that is released.
    constexpr std::chrono::milliseconds finalize_limit =
        heartbeat_interval + std::chrono::seconds(4);

    // The stuck observer is released after this, so that a finalize() that
    // waits for it (as it used to) still ends, and the test fails instead of
    // hanging. Well beyond finalize_limit.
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

    // The events an observer got.
    struct event_recorder
    {
        mutable hpx::spinlock mtx;
        std::vector<hpx::supervision::event> events;

        void record(hpx::supervision::lifecycle_event_notification const& n)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            events.push_back(n.event);
        }

        bool got(hpx::supervision::event const ev) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return std::ranges::find(events, ev) != events.end();
        }
    };

    // Used on locality 1 only. The callback of the stuck observer returns
    // right away for every event but completed, for which it doesn't return
    // before it is released: to the leaving locality it looks like an
    // observer that hangs. The flags publish no other data, relaxed accesses
    // suffice.
    std::atomic<bool> stuck_got_completed{false};
    std::atomic<bool> stuck_released{false};
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Actions run on locality 1

void init_here()
{
    peer_registry() =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
}
HPX_PLAIN_ACTION(init_here, init_here_action)

// Leaves (hpx::supervision::finalize()), returns how long that took in
// milliseconds.
std::int64_t finalize_here()
{
    auto const start = std::chrono::steady_clock::now();
    hpx::supervision::finalize();
    auto const elapsed = std::chrono::steady_clock::now() - start;

    peer_registry() = hpx::supervision::registry();
    return std::chrono::duration_cast<std::chrono::milliseconds>(elapsed)
        .count();
}
HPX_PLAIN_ACTION(finalize_here, finalize_here_action)

// Registers the stuck observer of this locality's own lifecycle, see
// stuck_got_completed. It is released at the latest after release_after, so
// that a finalize() that waits for it (as it used to) still ends, and the
// test fails instead of hanging.
hpx::id_type register_stuck_observer_here()
{
    using hpx::supervision::event;

    hpx::id_type const here = hpx::find_here();
    hpx::id_type const stuck = hpx::supervision::register_observer(
        here, [](hpx::supervision::lifecycle_event_notification const& n) {
            if (n.event == event::completed)
            {
                stuck_got_completed.store(true, std::memory_order_relaxed);
                while (!stuck_released.load(std::memory_order_relaxed))
                {
                    hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            }
            return true;
        });

    hpx::post([] {
        auto const deadline = std::chrono::steady_clock::now() + release_after;
        while (!stuck_released.load(std::memory_order_relaxed) &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        stuck_released.store(true, std::memory_order_relaxed);
    });
    return stuck;
}
HPX_PLAIN_ACTION(register_stuck_observer_here, register_stuck_observer_action)

bool stuck_got_completed_here()
{
    return stuck_got_completed.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(stuck_got_completed_here, stuck_got_completed_action)

bool stuck_released_here()
{
    return stuck_released.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(stuck_released_here, stuck_released_action)

void release_stuck_here()
{
    stuck_released.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(release_stuck_here, release_stuck_action)

///////////////////////////////////////////////////////////////////////////////
void test_leave_notifies_observers(hpx::id_type const& peer)
{
    using hpx::supervision::event;

    // The peer starts first: this locality isn't registered yet, so the peer
    // doesn't join it.
    init_here_action()(peer);

    // The stuck observer of the peer's own lifecycle, on the peer.
    hpx::id_type const stuck = register_stuck_observer_action()(peer);

    // This locality supervises the peer: its discovery pass joins it, the
    // explicit join makes sure (it returns the existing entry otherwise).
    hpx::supervision::registry const local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    hpx::supervision::joined_peer const joined =
        local_registry.join(hpx::launch::sync, peer);
    HPX_TEST_EQ(joined.target, peer);

    // The peer's state has been mirrored here (its heartbeat runs).
    HPX_TEST(wait_until([&] {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(peer, ec);
        return !ec && state.last_event == event::running;
    }));

    // The hub watches the peer only through the state mirrored here.
    event_recorder hub;
    hpx::id_type const hub_handle = hpx::supervision::register_observer(
        peer, [&hub](hpx::supervision::lifecycle_event_notification const& n) {
            hub.record(n);
            return true;
        });

    // The peer leaves in bounded time, although the stuck observer doesn't
    // return.
    std::int64_t const elapsed = finalize_here_action()(peer);
    HPX_TEST_LT(elapsed, static_cast<std::int64_t>(finalize_limit.count()));

    // The stuck observer got completed (possibly only after finalize()
    // returned, its delivery goes on in the background), and so did the
    // registry's observer: the peer's state mirrored here latched completed.
    HPX_TEST(wait_until([&] { return stuck_got_completed_action()(peer); }));
    HPX_TEST(wait_until([&] {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(peer, ec);
        return !ec && state.last_event == event::completed;
    }));

    // The hub was told, before the stuck observer was released.
    HPX_TEST(wait_until([&] { return hub.got(event::completed); }));
    HPX_TEST(!stuck_released_action()(peer));

    // This locality stopped probing the peer: the registry evicted it.
    HPX_TEST(wait_until([&] {
        auto const peers = hpx::supervision::testing::local_snapshot_peers();
        return std::ranges::none_of(
            peers, [&](auto const& p) { return p.peer_locality == peer; });
    }));

    // Admission to the peer is refused for the epoch it left.
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(peer, ec);
        HPX_TEST(!ec);
        HPX_TEST(hpx::supervision::check_admission(peer, state.epoch) ==
            hpx::supervision::dispatch_outcome::rejected_fenced);
    }

    release_stuck_action()(peer);

    hpx::supervision::unregister_observer(hub_handle);
    {
        // The peer refuses new observers once it left, but still removes
        // the ones it has.
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::supervision::unregister_observer(
            hpx::launch::sync, peer, stuck, ec);
    }

    hpx::supervision::finalize();
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_leave_notifies_observers(peers.front());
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
