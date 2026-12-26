//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Failure detection suspects a peer before it fences it: once the peer has
// missed two heartbeat intervals, the state the supervising locality mirrors
// for it goes to event::losing_locality, and the observers of that state are
// told. The fence follows as before, much later. While suspected:
//   - dispatch to the peer is still admitted (it may only be late);
//   - the peer's next sign of life in the same epoch clears the suspicion
//     (losing_locality -> running);
//   - a suspected peer may still leave normally (losing_locality ->
//     completed).
// Observers of the mirrored state get all three transitions.
//
// Locality 0 drives the test and supervises locality 1, whose heartbeat is
// stopped to make it silent. The failure-detection timeout is set in
// CMakeLists.txt (4000 ms): the heartbeat interval is 1 s, a peer is
// suspected after about 2 s of silence, and fenced after about 8 s.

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

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <vector>

using hpx::supervision::event;

namespace {

    // short: the other locality may not have registered its registry yet,
    // discovery waits for it until this ran out
    constexpr std::chrono::milliseconds discovery_timeout{500};

    // A peer is suspected after two heartbeat intervals (2 s here), and
    // fenced after about two failure-detection timeouts (8 s). Waiting this
    // long for the suspicion leaves room for a loaded machine, and still
    // sees it before the fence.
    constexpr std::chrono::seconds suspicion_timeout{6};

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

    // The events an observer got, in the order it got them.
    struct event_recorder
    {
        mutable hpx::spinlock mtx;
        std::vector<event> events;

        void record(hpx::supervision::lifecycle_event_notification const& n)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            events.push_back(n.event);
        }

        std::size_t count(event const ev) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return static_cast<std::size_t>(std::ranges::count(events, ev));
        }

        // The event got right before the first ev, or unknown.
        event before_first(event const ev) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            auto const it = std::ranges::find(events, ev);
            return it == events.end() || it == events.begin() ? event::unknown :
                                                                *std::prev(it);
        }

        // The event got right after the last ev, or unknown.
        event after_last(event const ev) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            auto const it =
                std::ranges::find(events.rbegin(), events.rend(), ev);
            return it == events.rend() || it == events.rbegin() ?
                event::unknown :
                *std::prev(it);
        }
    };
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

// Publishes ev for this locality in its current epoch, as its heartbeat
// (running) or its leave (completed) would.
void publish_here(event const ev)
{
    hpx::id_type const here = hpx::find_here();
    auto const state = hpx::supervision::query_state(here);
    hpx::supervision::publish_event(here, ev, state.epoch);
}
HPX_PLAIN_ACTION(publish_here, publish_here_action)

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
    auto state = hpx::supervision::query_state(peer, ec);
    HPX_TEST(!ec);
    return state;
}

void test_suspicion(hpx::id_type const& peer)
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

    // The hub watches the peer through the state mirrored here.
    event_recorder hub;
    hpx::id_type const hub_handle = hpx::supervision::register_observer(
        peer, [&hub](hpx::supervision::lifecycle_event_notification const& n) {
            hub.record(n);
            return true;
        });

    // The peer falls silent and is suspected, well before it is fenced.
    suspend_heartbeat_here_action()(peer);
    HPX_TEST(wait_until([&] { return hub.count(event::losing_locality) == 1; },
        suspicion_timeout));
    HPX_TEST_EQ(hub.count(event::failed), static_cast<std::size_t>(0));

    // A suspected peer is still admitted.
    {
        auto const state = mirrored_state(peer);
        HPX_TEST(state.last_event == event::losing_locality);
        HPX_TEST(hpx::supervision::check_admission(peer, state.epoch) ==
            hpx::supervision::dispatch_outcome::admitted);
    }

    // Its next sign of life in the same epoch clears the suspicion.
    publish_here_action()(peer, event::running);
    HPX_TEST(wait_until([&] {
        return hub.after_last(event::losing_locality) == event::running;
    }));
    HPX_TEST(wait_until(
        [&] { return mirrored_state(peer).last_event == event::running; }));

    // Still silent: suspected again, and then it leaves normally.
    HPX_TEST(wait_until([&] { return hub.count(event::losing_locality) == 2; },
        suspicion_timeout));
    HPX_TEST_EQ(hub.count(event::failed), static_cast<std::size_t>(0));

    publish_here_action()(peer, event::completed);
    HPX_TEST(wait_until([&] { return hub.count(event::completed) == 1; }));
    HPX_TEST(hub.before_first(event::completed) == event::losing_locality);
    HPX_TEST(mirrored_state(peer).last_event == event::completed);

    // never fenced
    HPX_TEST_EQ(hub.count(event::failed), static_cast<std::size_t>(0));

    hpx::supervision::unregister_observer(hub_handle);

    finalize_here_action()(peer);
    hpx::supervision::finalize();
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_suspicion(peers.front());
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
