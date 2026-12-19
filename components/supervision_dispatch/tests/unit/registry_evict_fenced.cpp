//  Copyright (c) 2026 Rohan Pattanayak
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Regression tests for #7924: a lifecycle transition of a fenced peer that
// happens between registry::evict_fenced()'s terminal check and its removal of
// the peer's entry must not let the eviction remove an entry whose local state
// has become active again. testing::set_evict_fenced_hook_for_testing() runs
// code in exactly that window, so the interleavings below are deterministic.
//
// The peer is this locality itself, so the lifecycle observer join()
// registered is notified synchronously by a local publish_event(), and a
// failure-detection fence is simulated by publish_event_no_notify(), which
// latches the terminal state without notifying that observer, the same way a
// fence by failure detection never reaches the peer's own observers.
//
// testing::set_lifecycle_mirror_hook_for_testing() holds the observer while
// it mirrors a notification, which evict_fenced() has to treat as in flight.
// A local publish_event() waits for the observers it notifies, so a
// notification whose mirroring is held is published from a separate task.
//
// #8030: since the peer is this locality, a publication changes its local
// state before the lifecycle observer runs at all.
// testing::set_lifecycle_observer_hook_for_testing() holds the observer in
// that window, before it announces a mirroring.
//
// A registry::leave() waits for the mirrorings in flight for the entry it
// found, like a terminal eviction does. It must still remove that entry once
// they finish, and only that entry, not one the peer joined again with in the
// meantime. testing::set_evict_peer_wait_hook_for_testing() holds a leave
// right after it woke up, before it looks at the entry again.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_main.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace {

    void evict_fenced_sync(hpx::supervision::registry const& r,
        hpx::id_type const& peer_locality, std::uint64_t const generation)
    {
        // registry::evict_fenced() is fire-and-forget, wait for it here
        hpx::async<hpx::supervision::server::registry::evict_fenced_action>(
            r.get_id(), peer_locality, generation)
            .get();
    }

    // registry::leave() is fire-and-forget, the returned future becomes ready
    // once it is done
    hpx::future<void> leave_async(hpx::supervision::registry const& r,
        hpx::id_type const& peer_locality, std::uint64_t const generation)
    {
        return hpx::async<hpx::supervision::server::registry::leave_action>(
            r.get_id(), peer_locality, generation);
    }

    std::vector<hpx::supervision::server::peer_snapshot> snapshot(
        hpx::supervision::registry const& r)
    {
        return r.snapshot_peers(hpx::launch::sync);
    }

    // The join_epoch of the registry's only entry.
    std::uint64_t join_epoch_of(hpx::supervision::registry const& r)
    {
        auto const peers = snapshot(r);
        HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
        return peers.empty() ? 0 : peers.front().join_epoch;
    }

    hpx::supervision::lifecycle_state local_state(
        hpx::id_type const& peer_locality)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto state = hpx::supervision::query_state(peer_locality, ec);
        HPX_TEST(!ec);
        return state;
    }

    void publish(hpx::id_type const& peer_locality,
        hpx::supervision::event const ev, std::uint64_t const epoch)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::supervision::publish_event(peer_locality, ev, epoch, ec);
        HPX_TEST(!ec);
    }

    // Latches event::failed on peer_locality's local state, as failure
    // detection does, without the peer's lifecycle observer seeing it.
    void fence(hpx::id_type const& peer_locality, std::uint64_t const epoch)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::supervision::publish_event_no_notify(
            peer_locality, hpx::supervision::event::failed, epoch, ec);
        HPX_TEST(!ec);
        HPX_TEST(hpx::supervision::is_terminal(
            local_state(peer_locality).last_event));
    }

    struct joined
    {
        // the generation of the peer's new registry entry
        std::uint64_t generation;

        // the epoch the peer's local state was seeded at
        std::uint64_t epoch;
    };

    joined join(
        hpx::supervision::registry const& r, hpx::id_type const& peer_locality)
    {
        hpx::supervision::joined_peer const joined_peer =
            r.join(hpx::launch::sync, peer_locality);

        auto const peers = snapshot(r);
        HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
        std::uint64_t const generation =
            peers.empty() ? 0 : peers.front().generation;

        // join() returns the generation of the entry it holds
        HPX_TEST_EQ(joined_peer.generation, generation);

        auto const state = local_state(peer_locality);
        HPX_TEST(state.last_event == hpx::supervision::event::started);
        return {.generation = generation, .epoch = state.epoch};
    }

    void wait_until_evicted(hpx::supervision::registry const& r)
    {
        // Reactive eviction runs via hpx::post() from the lifecycle observer.
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (
            !snapshot(r).empty() && std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::yield();
        }
        HPX_TEST(snapshot(r).empty());
    }

    struct reset_hook
    {
        ~reset_hook()
        {
            hpx::supervision::testing::set_evict_fenced_hook_for_testing({});
        }
    };

    // Holds the first call of the testing hook `install` sets, until release()
    // is called or this goes out of scope.
    struct hold_first_call
    {
        using install_type = void (*)(hpx::function<void()>);

        explicit hold_first_call(install_type const install_hook)
          : install(install_hook)
        {
            install([this] {
                if (!held.exchange(true))
                {
                    announced.set_value();
                    released_f.wait();
                }
            });
        }

        hold_first_call(hold_first_call const&) = delete;
        hold_first_call& operator=(hold_first_call const&) = delete;

        ~hold_first_call()
        {
            install({});
            release();
        }

        void wait_until_held()
        {
            announced_f.get();
        }

        void release()
        {
            if (!release_done.exchange(true))
            {
                released.set_value();
            }
        }

        install_type install;
        std::atomic<bool> held{false};
        std::atomic<bool> release_done{false};
        hpx::promise<void> announced;
        hpx::future<void> announced_f = announced.get_future();
        hpx::promise<void> released;
        hpx::shared_future<void> released_f = released.get_future().share();
    };

    // Holds the first mirroring a lifecycle observer starts in flight.
    struct hold_first_mirror : hold_first_call
    {
        hold_first_mirror()
          : hold_first_call(&hpx::supervision::testing::
                    set_lifecycle_mirror_hook_for_testing)
        {
        }
    };

    // Holds the first notification a lifecycle observer receives, before it
    // announces a mirroring.
    struct hold_first_observer : hold_first_call
    {
        hold_first_observer()
          : hold_first_call(&hpx::supervision::testing::
                    set_lifecycle_observer_hook_for_testing)
        {
        }
    };

    // Holds back the first registry::evict_peer() call before it looks at the
    // peer's entry.
    struct hold_first_evict_peer : hold_first_call
    {
        hold_first_evict_peer()
          : hold_first_call(
                &hpx::supervision::testing::set_evict_peer_hook_for_testing)
        {
        }
    };

    // Holds the first registry::evict_peer() call that wakes up from waiting
    // for the mirrorings in flight, before it looks at the peer's entry again.
    struct hold_first_evict_peer_wait : hold_first_call
    {
        hold_first_evict_peer_wait()
          : hold_first_call(&hpx::supervision::testing::
                    set_evict_peer_wait_hook_for_testing)
        {
        }
    };

    // Waits up to 5 seconds for pred() to become true.
    template <typename Pred>
    bool wait_for(Pred&& pred)
    {
        auto const deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!pred() && std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::yield();
        }
        return pred();
    }
}    // namespace

// The peer comes back with a newer epoch after evict_fenced() found it fenced
// but before it removed the entry. The newer lifecycle wins: the entry stays,
// its local state stays active, and its observers stay registered, so the
// peer is still monitored.
void test_newer_lifecycle_between_check_and_removal_wins()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const generation = peer.generation;
    std::uint64_t const epoch = peer.epoch;
    fence(here, epoch);

    bool hook_ran = false;
    reset_hook const reset;
    hpx::supervision::testing::set_evict_fenced_hook_for_testing([&] {
        hook_ran = true;
        publish(here, hpx::supervision::event::started, epoch + 1);
    });

    evict_fenced_sync(r, here, generation);
    hpx::supervision::testing::set_evict_fenced_hook_for_testing({});
    HPX_TEST(hook_ran);

    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, generation);
    }

    auto const state = local_state(here);
    HPX_TEST(state.last_event == hpx::supervision::event::started);
    HPX_TEST_EQ(state.epoch, epoch + 1);

    // The lifecycle observer is still registered: a terminal event the peer
    // reports for its new epoch evicts it through the reactive path.
    publish(here, hpx::supervision::event::running, epoch + 1);
    publish(here, hpx::supervision::event::completed, epoch + 1);
    wait_until_evicted(r);
}

// Nothing happens between the terminal check and the removal, so the eviction
// wins: the peer is removed, and its fence stays in place as a tombstone. A
// later join() creates a new entry, which is what restores monitoring.
void test_eviction_without_newer_lifecycle_keeps_tombstone()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const generation = peer.generation;
    std::uint64_t const epoch = peer.epoch;
    fence(here, epoch);

    evict_fenced_sync(r, here, generation);
    HPX_TEST(snapshot(r).empty());

    auto const state = local_state(here);
    HPX_TEST(state.last_event == hpx::supervision::event::failed);
    HPX_TEST_EQ(state.epoch, epoch);

    // Evicting it again is a no-op.
    evict_fenced_sync(r, here, generation);
    HPX_TEST(snapshot(r).empty());

    r.join(hpx::launch::sync, here);
    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_NEQ(peers.front().generation, generation);
    }
    HPX_TEST(!hpx::supervision::is_terminal(local_state(here).last_event));

    // The new entry is monitored again.
    std::uint64_t const new_epoch = local_state(here).epoch;
    publish(here, hpx::supervision::event::running, new_epoch);
    publish(here, hpx::supervision::event::completed, new_epoch);
    wait_until_evicted(r);
}

// A newer lifecycle is mirrored between the check and the removal, but is
// fenced again before the removal. evict_fenced() backs off, since it cannot
// tell from its earlier check which state is current. A peer that stays
// fenced is evicted by the next call, as failure detection makes on its next
// sweep, and its newer fence stays in place as the tombstone.
void test_peer_that_stays_fenced_is_evicted_by_next_call()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const generation = peer.generation;
    std::uint64_t const epoch = peer.epoch;
    fence(here, epoch);

    reset_hook const reset;
    hpx::supervision::testing::set_evict_fenced_hook_for_testing([&] {
        publish(here, hpx::supervision::event::started, epoch + 1);
        fence(here, epoch + 1);
    });

    evict_fenced_sync(r, here, generation);
    hpx::supervision::testing::set_evict_fenced_hook_for_testing({});
    HPX_TEST_EQ(snapshot(r).size(), static_cast<std::size_t>(1));

    evict_fenced_sync(r, here, generation);
    HPX_TEST(snapshot(r).empty());

    auto const state = local_state(here);
    HPX_TEST(state.last_event == hpx::supervision::event::failed);
    HPX_TEST_EQ(state.epoch, epoch + 1);
}

// A notification is being mirrored when evict_fenced() starts. The local state
// is terminal already (the peer is this locality, so its publish_event()
// latched the state before notifying), but evict_fenced() cannot know whether
// the mirroring will leave it so, and backs off right away. Once the mirroring
// finishes, the terminal event it mirrored evicts the peer through the
// reactive path.
void test_mirror_in_flight_when_eviction_starts_backs_off()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const generation = peer.generation;
    std::uint64_t const epoch = peer.epoch;

    hold_first_mirror hold;
    hpx::future<void> published = hpx::async(
        [&] { publish(here, hpx::supervision::event::failed, epoch); });
    hold.wait_until_held();
    HPX_TEST(hpx::supervision::is_terminal(local_state(here).last_event));

    evict_fenced_sync(r, here, generation);

    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, generation);
    }

    hold.release();
    published.get();
    wait_until_evicted(r);

    auto const state = local_state(here);
    HPX_TEST(state.last_event == hpx::supervision::event::failed);
    HPX_TEST_EQ(state.epoch, epoch);
}

// The peer comes back with a newer epoch after evict_fenced() found it fenced,
// and its observer is still mirroring that when evict_fenced() would remove
// the entry, so no mirroring has been recorded as done yet. evict_fenced()
// must count the mirroring in flight and back off, leaving the peer
// monitored.
void test_mirror_in_flight_after_terminal_check_backs_off()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const generation = peer.generation;
    std::uint64_t const epoch = peer.epoch;
    fence(here, epoch);

    hold_first_mirror hold;
    hpx::future<void> published;

    bool hook_ran = false;
    reset_hook const reset;
    hpx::supervision::testing::set_evict_fenced_hook_for_testing([&] {
        hook_ran = true;
        published = hpx::async([&] {
            publish(here, hpx::supervision::event::started, epoch + 1);
        });
        hold.wait_until_held();
    });

    evict_fenced_sync(r, here, generation);
    hpx::supervision::testing::set_evict_fenced_hook_for_testing({});
    HPX_TEST(hook_ran);

    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, generation);
    }

    hold.release();
    published.get();

    auto const state = local_state(here);
    HPX_TEST(state.last_event == hpx::supervision::event::started);
    HPX_TEST_EQ(state.epoch, epoch + 1);

    // The lifecycle observer is still registered.
    publish(here, hpx::supervision::event::running, epoch + 1);
    publish(here, hpx::supervision::event::completed, epoch + 1);
    wait_until_evicted(r);
}

// A terminal notification's eviction runs while a notification for a newer
// epoch is still being mirrored, before that mirroring moved the entry's
// join_epoch forward. The eviction waits for the mirroring to finish and then
// leaves the entry alone: it keeps its generation, moves on to the newer
// epoch, and its lifecycle observer stays registered.
void test_terminal_eviction_waits_for_newer_mirror()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const generation = peer.generation;
    std::uint64_t const epoch = peer.epoch;

    // The terminal notification schedules evict_peer(), hold it back.
    hold_first_evict_peer hold_evict;
    publish(here, hpx::supervision::event::failed, epoch);
    hold_evict.wait_until_held();

    hold_first_mirror hold_mirror;
    hpx::future<void> published = hpx::async(
        [&] { publish(here, hpx::supervision::event::started, epoch + 1); });
    hold_mirror.wait_until_held();

    std::size_t const waiting = hpx::supervision::testing::
        evict_peers_waiting_for_mirrors_for_testing();
    hold_evict.release();
    HPX_TEST(wait_for([&] {
        return hpx::supervision::testing::
                   evict_peers_waiting_for_mirrors_for_testing() > waiting;
    }));

    hold_mirror.release();
    published.get();
    HPX_TEST(wait_for([&] {
        return hpx::supervision::testing::
                   evict_peers_waiting_for_mirrors_for_testing() == waiting;
    }));

    // snapshot_peers() takes the registry's lock, so it sees what the woken
    // eviction decided.
    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, generation);
        HPX_TEST_EQ(peers.front().join_epoch, epoch + 1);
    }

    // The lifecycle observer is still registered.
    publish(here, hpx::supervision::event::running, epoch + 1);
    publish(here, hpx::supervision::event::completed, epoch + 1);
    wait_until_evicted(r);
}

// #8030: the peer publishes a newer epoch after evict_fenced() found it
// fenced. The publication has already changed the local state, but its
// lifecycle observer has not run yet when evict_fenced() would remove the
// entry, so nothing is in flight and nothing was mirrored. evict_fenced() must
// still see the newer state and back off: the entry stays, and its observers
// stay registered, so the peer is still monitored.
void test_self_join_publication_before_observer_runs_wins()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const generation = peer.generation;
    std::uint64_t const epoch = peer.epoch;
    fence(here, epoch);

    hold_first_observer hold;
    hpx::future<void> published;

    bool hook_ran = false;
    reset_hook const reset;
    hpx::supervision::testing::set_evict_fenced_hook_for_testing([&] {
        hook_ran = true;
        published = hpx::async([&] {
            publish(here, hpx::supervision::event::started, epoch + 1);
        });
        hold.wait_until_held();

        // The state changed, the observer has not announced a mirroring.
        auto const state = local_state(here);
        HPX_TEST(state.last_event == hpx::supervision::event::started);
        HPX_TEST_EQ(state.epoch, epoch + 1);
    });

    evict_fenced_sync(r, here, generation);
    hpx::supervision::testing::set_evict_fenced_hook_for_testing({});
    HPX_TEST(hook_ran);

    auto peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, generation);
    }

    hold.release();
    published.get();

    // The observer mirrored the newer epoch.
    peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, generation);
        HPX_TEST_EQ(peers.front().join_epoch, epoch + 1);
    }

    auto const state = local_state(here);
    HPX_TEST(state.last_event == hpx::supervision::event::started);
    HPX_TEST_EQ(state.epoch, epoch + 1);

    // The lifecycle observer is still registered.
    publish(here, hpx::supervision::event::running, epoch + 1);
    publish(here, hpx::supervision::event::completed, epoch + 1);
    wait_until_evicted(r);
}

// The peer reported a terminal event, so an evict_peer() for that epoch is
// queued, and evict_fenced() runs as well. Between evict_fenced()'s terminal
// check and its removal, the peer starts a newer epoch. Its lifecycle observer
// announces the mirroring right away, so the queued evict_peer() waits for it
// and then leaves the entry alone, and evict_fenced() backs off. The peer
// stays registered and monitored at its newer epoch.
void test_queued_terminal_eviction_during_evict_fenced_keeps_newer_epoch()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const generation = peer.generation;
    std::uint64_t const epoch = peer.epoch;

    // The terminal notification schedules evict_peer(), hold it back.
    hold_first_evict_peer hold_evict;
    publish(here, hpx::supervision::event::failed, epoch);
    hold_evict.wait_until_held();

    hold_first_mirror hold_mirror;
    hpx::future<void> published;
    std::size_t const waiting = hpx::supervision::testing::
        evict_peers_waiting_for_mirrors_for_testing();

    bool hook_ran = false;
    reset_hook const reset;
    hpx::supervision::testing::set_evict_fenced_hook_for_testing([&] {
        hook_ran = true;
        published = hpx::async([&] {
            publish(here, hpx::supervision::event::started, epoch + 1);
        });
        hold_mirror.wait_until_held();

        // The newer epoch's mirroring is in flight, the queued eviction for
        // the older one has to wait for it.
        hold_evict.release();
        HPX_TEST(wait_for([&] {
            return hpx::supervision::testing::
                       evict_peers_waiting_for_mirrors_for_testing() > waiting;
        }));
    });

    evict_fenced_sync(r, here, generation);
    hpx::supervision::testing::set_evict_fenced_hook_for_testing({});
    HPX_TEST(hook_ran);

    hold_mirror.release();
    published.get();
    HPX_TEST(wait_for([&] {
        return hpx::supervision::testing::
                   evict_peers_waiting_for_mirrors_for_testing() == waiting;
    }));

    // snapshot_peers() takes the registry's lock, so it sees what the woken
    // eviction decided.
    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, generation);
        HPX_TEST_EQ(peers.front().join_epoch, epoch + 1);
    }

    auto const state = local_state(here);
    HPX_TEST(state.last_event == hpx::supervision::event::started);
    HPX_TEST_EQ(state.epoch, epoch + 1);

    // The lifecycle observer is still registered.
    publish(here, hpx::supervision::event::running, epoch + 1);
    publish(here, hpx::supervision::event::completed, epoch + 1);
    wait_until_evicted(r);
}

// An evict_fenced() call for an entry that was evicted already leaves the
// entry the peer joined again with alone, even though that one is fenced too,
// so only the generation check stops it. A call for the new entry's
// generation evicts it.
void test_stale_generation_eviction_keeps_rejoined_entry()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    fence(here, peer.epoch);
    evict_fenced_sync(r, here, peer.generation);
    HPX_TEST(snapshot(r).empty());

    joined const rejoined = join(r, here);
    HPX_TEST_NEQ(rejoined.generation, peer.generation);
    fence(here, rejoined.epoch);

    evict_fenced_sync(r, here, peer.generation);
    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, rejoined.generation);
    }

    evict_fenced_sync(r, here, rejoined.generation);
    HPX_TEST(snapshot(r).empty());

    auto const state = local_state(here);
    HPX_TEST(state.last_event == hpx::supervision::event::failed);
    HPX_TEST_EQ(state.epoch, rejoined.epoch);
}

// A leave() finds the peer's entry while a newer epoch is being mirrored for
// it, and waits for that mirroring, which moves the entry's join_epoch
// forward. The leave still removes the entry it found, as fan_out_join()
// relies on to retract a join that timed out.
void test_waiting_leave_removes_entry_after_epoch_moves_on()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);
    std::uint64_t const epoch = peer.epoch;
    std::uint64_t const join_epoch = join_epoch_of(r);
    HPX_TEST_EQ(join_epoch, epoch);

    hold_first_mirror hold_mirror;
    hpx::future<void> published = hpx::async(
        [&] { publish(here, hpx::supervision::event::started, epoch + 1); });
    hold_mirror.wait_until_held();

    std::size_t const waiting = hpx::supervision::testing::
        evict_peers_waiting_for_mirrors_for_testing();
    hpx::future<void> left = leave_async(r, here, peer.generation);
    HPX_TEST(wait_for([&] {
        return hpx::supervision::testing::
                   evict_peers_waiting_for_mirrors_for_testing() > waiting;
    }));

    hold_mirror.release();
    published.get();
    left.get();

    HPX_TEST(snapshot(r).empty());
}

// A leave() waiting for a mirroring is bound to the entry it found. That
// entry is removed and the peer joins again at the same join_epoch before
// the leave looks again: the leave leaves the new entry alone, and its
// lifecycle observer stays registered.
void test_waiting_leave_keeps_rejoined_entry()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    // A graceful leave forgets the peer's local state, so the joins below
    // start from the same epoch.
    leave_async(r, here, join(r, here).generation).get();
    HPX_TEST(snapshot(r).empty());

    joined const peer = join(r, here);
    std::uint64_t const join_epoch = join_epoch_of(r);

    // A mirroring within the entry's epoch, join_epoch stays where it is.
    hold_first_mirror hold_mirror;
    hpx::future<void> published = hpx::async(
        [&] { publish(here, hpx::supervision::event::running, peer.epoch); });
    hold_mirror.wait_until_held();

    hold_first_evict_peer_wait hold_wait;
    std::size_t const waiting = hpx::supervision::testing::
        evict_peers_waiting_for_mirrors_for_testing();
    hpx::future<void> left = leave_async(r, here, peer.generation);
    HPX_TEST(wait_for([&] {
        return hpx::supervision::testing::
                   evict_peers_waiting_for_mirrors_for_testing() > waiting;
    }));

    hold_mirror.release();
    published.get();
    hold_wait.wait_until_held();

    // Another leave removes the entry, and the peer joins again.
    leave_async(r, here, peer.generation).get();
    HPX_TEST(snapshot(r).empty());

    joined const rejoined = join(r, here);
    HPX_TEST_NEQ(rejoined.generation, peer.generation);
    HPX_TEST_EQ(join_epoch_of(r), join_epoch);

    hold_wait.release();
    left.get();

    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, rejoined.generation);
    }

    // The lifecycle observer is still registered.
    publish(here, hpx::supervision::event::running, rejoined.epoch);
    publish(here, hpx::supervision::event::completed, rejoined.epoch);
    wait_until_evicted(r);
}

// Two joins of the same peer each hold a reference to its entry: the first
// leave() only releases its own, and the entry stays listed until the second
// one leaves as well. This keeps an automatic join when discovery withdraws
// its own join of the same peer.
void test_leave_releases_one_of_two_joins()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    joined const peer = join(r, here);

    // the second join finds the entry ready and returns it
    HPX_TEST_EQ(r.join(hpx::launch::sync, here).generation, peer.generation);

    leave_async(r, here, peer.generation).get();
    auto const peers = snapshot(r);
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        HPX_TEST_EQ(peers.front().generation, peer.generation);
    }

    leave_async(r, here, peer.generation).get();
    HPX_TEST(snapshot(r).empty());
}

// registry::leave() with what join() returned releases the reference of
// that join, the same way
void test_leave_with_joined_peer()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    hpx::supervision::joined_peer const first = r.join(hpx::launch::sync, here);
    hpx::supervision::joined_peer const second =
        r.join(hpx::launch::sync, here);
    HPX_TEST_EQ(first.join_epoch, second.join_epoch);

    r.leave(here, first).get();
    HPX_TEST_EQ(snapshot(r).size(), static_cast<std::size_t>(1));

    r.leave(here, second).get();
    HPX_TEST(snapshot(r).empty());

    // nothing is left to release
    r.leave(here, second).get();
    HPX_TEST(snapshot(r).empty());
}

// The peer starts a new lifecycle while it is joined: its entry stays, at
// the newer join epoch, and a later join() returns that epoch. A leave()
// with what the first join() returned still releases that join's reference,
// whatever epoch the entry is at now, so both leaves together remove it.
void test_leave_after_epoch_moved_on()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::registry const r(here);

    hpx::supervision::joined_peer const first = r.join(hpx::launch::sync, here);

    // the lifecycle observer moves the entry on to the newer epoch
    publish(here, hpx::supervision::event::started, first.join_epoch + 1);
    HPX_TEST(wait_for([&] { return join_epoch_of(r) > first.join_epoch; }));

    hpx::supervision::joined_peer const second =
        r.join(hpx::launch::sync, here);
    HPX_TEST_EQ(second.join_epoch, first.join_epoch + 1);
    HPX_TEST_EQ(second.generation, first.generation);

    r.leave(here, first).get();
    HPX_TEST_EQ(snapshot(r).size(), static_cast<std::size_t>(1));

    r.leave(here, second).get();
    HPX_TEST(snapshot(r).empty());
}

int main()
{
    test_newer_lifecycle_between_check_and_removal_wins();
    test_eviction_without_newer_lifecycle_keeps_tombstone();
    test_peer_that_stays_fenced_is_evicted_by_next_call();
    test_mirror_in_flight_when_eviction_starts_backs_off();
    test_mirror_in_flight_after_terminal_check_backs_off();
    test_terminal_eviction_waits_for_newer_mirror();
    test_self_join_publication_before_observer_runs_wins();
    test_queued_terminal_eviction_during_evict_fenced_keeps_newer_epoch();
    test_stale_generation_eviction_keeps_rejoined_entry();
    test_waiting_leave_removes_entry_after_epoch_moves_on();
    test_waiting_leave_keeps_rejoined_entry();
    test_leave_releases_one_of_two_joins();
    test_leave_with_joined_peer();
    test_leave_after_epoch_moved_on();

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
