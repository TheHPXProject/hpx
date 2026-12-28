//  Copyright (c) 2026 Rohan Pattanayak
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An observer that never returns from its callback must not keep the registry
// on its locality from getting the heartbeats of the peer both of them observe.
// The registry would take the peer for silent, and fence it although it is
// alive (#9037).
//
// Locality 0 drives the test and supervises locality 1. An observer on locality
// 0 that watches the state of locality 1 is stuck with the first event it gets
// for several failure-detection timeouts (set in CMakeLists.txt). Another
// observer on locality 0 has to get the peer's events meanwhile, in order.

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
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

using hpx::supervision::event;
using hpx::supervision::lifecycle_event_notification;

namespace {

    // short, as the other locality may not have registered its registry yet,
    // and discovery waits for it until this ran out
    constexpr std::chrono::milliseconds discovery_timeout{500};

    // generous, for loaded CI machines
    constexpr std::chrono::seconds test_timeout{10};

    // How long the observer stays stuck. This is several failure-detection
    // timeouts (2000 ms), a registry that gets no heartbeats fences the peer
    // earlier.
    constexpr std::chrono::seconds stuck_time{8};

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

    // Used on locality 0 only.
    std::atomic<std::size_t> stuck_calls{0};
    std::atomic<bool> released{false};

    // The events an observer got, by their epochs and sequence numbers.
    struct event_recorder
    {
        mutable hpx::spinlock mtx;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> events;

        void record(lifecycle_event_notification const& n)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            events.emplace_back(n.epoch, n.event_sequence_number);
        }

        std::size_t size() const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return events.size();
        }

        // Whether the events came in the order they were published.
        bool in_order() const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return std::ranges::is_sorted(events);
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

void test_stuck_neighbor(hpx::id_type const& peer)
{
    // The peer starts first. This locality isn't registered yet, so the peer
    // doesn't join it.
    init_here_action()(peer);

    // Registered with the peer before the registry of this locality joins it,
    // so that a delivery to one observer after the other would notify it first.
    hpx::id_type const stuck = hpx::supervision::register_observer(
        hpx::launch::sync, peer, peer, [](lifecycle_event_notification const&) {
            ++stuck_calls;
            wait_until([] { return released.load(std::memory_order_acquire); },
                std::chrono::seconds(120));
            return true;
        });

    // This locality supervises the peer. Its discovery pass joins it, the
    // explicit join makes sure (it returns the existing entry otherwise).
    hpx::supervision::registry const local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    hpx::supervision::joined_peer const joined =
        local_registry.join(hpx::launch::sync, peer);
    HPX_TEST_EQ(joined.target, peer);

    auto const recorder = std::make_shared<event_recorder>();
    hpx::id_type const recording =
        hpx::supervision::register_observer(hpx::launch::sync, peer, peer,
            [recorder](lifecycle_event_notification const& n) {
                recorder->record(n);
                return true;
            });

    HPX_TEST(wait_until(
        [] { return stuck_calls.load(std::memory_order_acquire) == 1; }));
    HPX_TEST(wait_until(
        [&] { return mirrored_state(peer).last_event == event::running; }));

    hpx::this_thread::sleep_for(stuck_time);

    // The peer wasn't fenced (that is final), and is still supervised.
    HPX_TEST(mirrored_state(peer).last_event != event::failed);
    auto const peers = local_registry.snapshot_peers(hpx::launch::sync);
    HPX_TEST(std::ranges::any_of(
        peers, [&](auto const& p) { return p.peer_locality == peer; }));

    // The other observer still gets the peer's heartbeats, the stuck one got
    // no other event.
    std::size_t const received = recorder->size();
    HPX_TEST(wait_until([&] { return recorder->size() >= received + 2; }));
    HPX_TEST(recorder->in_order());
    HPX_TEST_EQ(stuck_calls.load(std::memory_order_acquire),
        static_cast<std::size_t>(1));

    released.store(true, std::memory_order_release);
    hpx::supervision::unregister_observer(hpx::launch::sync, peer, stuck);
    hpx::supervision::unregister_observer(hpx::launch::sync, peer, recording);

    finalize_here_action()(peer);
    hpx::supervision::finalize();
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_stuck_neighbor(peers.front());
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
