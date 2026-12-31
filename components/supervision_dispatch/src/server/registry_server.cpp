//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/supervision_dispatch/dispatch_api.hpp>
#include <hpx/supervision_dispatch/registry.hpp>
#include <hpx/supervision_dispatch/server/registry.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <ostream>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

HPX_REGISTER_ACTION(hpx::supervision::server::registry::join_action,
    supervision_dispatch_registry_join_action)
HPX_REGISTER_ACTION(hpx::supervision::server::registry::snapshot_peers_action,
    supervision_dispatch_registry_snapshot_peers_action)
HPX_REGISTER_ACTION(hpx::supervision::server::registry::leave_action,
    supervision_dispatch_registry_leave_action)
HPX_REGISTER_ACTION(hpx::supervision::server::registry::evict_fenced_action,
    supervision_dispatch_registry_evict_fenced_action)

namespace {

    // Testing infrastructure support: records the most recentlyt joined
    // locality , so tests can retrieve it via detail::last_join_locality() even
    // when join() goes on to throw (in which case it is otherwise never
    // handed back to the caller).
    hpx::spinlock last_join_locality_mtx;
    hpx::id_type last_join_locality_target;

    // Testing infrastructure support: a function tests install to run code at
    // a specific point of the registry, called with no lock held.
    struct testing_hook
    {
        void set(hpx::function<void()> hook)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            f = HPX_MOVE(hook);
        }

        void run()
        {
            hpx::function<void()> hook;
            {
                std::scoped_lock<hpx::spinlock> l(mtx);
                hook = f;
            }
            if (hook)
            {
                hook();
            }
        }

        hpx::spinlock mtx;
        hpx::function<void()> f;
    };

    // See hpx::supervision::testing::set_evict_fenced_hook_for_testing().
    testing_hook evict_fenced_hook;

    // See hpx::supervision::testing::set_lifecycle_mirror_hook_for_testing().
    testing_hook lifecycle_mirror_hook;

    // See hpx::supervision::testing::set_evict_peer_hook_for_testing().
    testing_hook evict_peer_hook;

    // See hpx::supervision::testing::set_lifecycle_observer_hook_for_testing().
    testing_hook lifecycle_observer_hook;

    // See hpx::supervision::testing::set_evict_peer_wait_hook_for_testing().
    testing_hook evict_peer_wait_hook;

    // See
    // hpx::supervision::testing::evict_peers_waiting_for_mirrors_for_testing().
    std::atomic<std::size_t> evict_peers_waiting_for_mirrors{0};

    // The number of registry entries on this locality that use the state it
    // keeps for a peer, see registry::local_state_use. There is no entry for a
    // peer that isn't used. The lock only spins: it is also taken while a
    // registry's mtx_ is held, and in a destructor.
    struct local_state_users
    {
        std::size_t count = 0;

        // a user that has left would have removed the state
        bool remove_after_last = false;

        // A successful join owns the shadow. If only provisional joins
        // remain, the last failure must restore a displaced tombstone.
        std::size_t joined = 0;
        bool fence_after_last = false;
        bool fencing = false;
    };

    hpx::util::spinlock local_state_uses_mtx;
    hpx::condition_variable_any local_fence_finished;
    std::map<std::pair<std::size_t, std::uint32_t>, local_state_users>
        local_state_uses;

    std::pair<std::size_t, std::uint32_t> local_state_key(
        hpx::id_type const& peer_locality)
    {
        return {hpx::get_runtime_instance_number(),
            hpx::naming::get_locality_id_from_id(peer_locality)};
    }

    // Removes the state this locality keeps for a peer, unless it is terminal,
    // see registry::cleanup_peer().
    void remove_local_state(hpx::id_type const& peer_locality)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(peer_locality, ec);
        if (ec || !hpx::supervision::is_terminal(state.last_event))
        {
            hpx::error_code ec1(hpx::throwmode::lightweight);
            hpx::supervision::remove_target(peer_locality, ec1);
        }
    }

    // See hpx::supervision::testing::set_join_hook_for_testing().
    testing_hook join_hook;

    // How a join of a peer continues the state this locality keeps for the
    // peer, see seed_from_local_state().
    struct local_seed
    {
        // the epoch the join starts (or continues) in that state
        std::uint64_t epoch = 0;

        // Whether the join publishes event::started for epoch. Not if the
        // state has progressed past "unknown" in it already (e.g. "started",
        // "running", "suspending"): re-publishing "started" would be an
        // illegal same-epoch transition, the join reuses the epoch then.
        bool publish_started = true;

        // Whether the join starts epoch over the tombstone of a fenced peer
        // (see registry::cleanup_peer()): a failed join has to leave the
        // tombstone in place then, see registry::undo_failed_join().
        bool over_tombstone = false;

        // Whether this locality kept a record of the peer before the join,
        // e.g. the terminal record of an earlier peer that was evicted. A
        // failed join must not remove it.
        bool had_record = false;
    };

    // Reads the state this locality keeps for peer_locality, which the join
    // is about to change, to decide how the join continues it. (A freshly
    // joined peer always reports "unknown"/epoch 0 for itself, so its own
    // state can't tell.)
    local_seed seed_from_local_state(hpx::id_type const& peer_locality)
    {
        // This join already owns a reservation. A final rollback can only
        // be in progress if it claimed the shadow before that reservation.
        auto const key = local_state_key(peer_locality);
        {
            std::unique_lock l(local_state_uses_mtx);
            local_fence_finished.wait(
                l, [&] { return !local_state_uses.at(key).fencing; });
        }

        local_seed seed;

        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const local_state =
            hpx::supervision::query_state(peer_locality, ec);
        if (ec || local_state.last_event == hpx::supervision::event::unknown)
        {
            seed.epoch = !ec ? local_state.epoch : 0;
            return seed;
        }

        seed.had_record = true;
        if (hpx::supervision::is_terminal(local_state.last_event))
        {
            // an earlier peer reached a terminal state, the joining one
            // starts a fresh epoch
            seed.epoch = local_state.epoch + 1;
            seed.over_tombstone = true;
        }
        else
        {
            seed.epoch = local_state.epoch;
            seed.publish_started = false;
        }
        return seed;
    }

    // The join epoch reported for a peer (joined_peer::join_epoch and
    // peer_snapshot::join_epoch, which failure detection keys its tracking
    // on): the seed epoch of this locality's state of the peer, or the
    // peer's own dispatch-cycle epoch (hpx::supervision::current_epoch(),
    // bumped once per successful init() on the peer) if that is ahead, e.g.
    // because the peer completed init() well before this join.
    //
    // The seed epoch itself must not be raised to it: it stays in the
    // epoch numbering of the peer's lifecycle state, in which the peer's own
    // lifecycle events (starting at epoch 0 for a fresh locality) must not
    // be rejected as stale against an epoch borrowed from the unrelated
    // dispatch-cycle counter.
    std::uint64_t reported_join_epoch(
        hpx::id_type const& peer_locality, std::uint64_t const seed_epoch)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        std::uint64_t const peer_epoch = hpx::supervision::current_epoch(
            hpx::launch::sync, peer_locality, ec);
        return !ec ? (std::max) (peer_epoch, seed_epoch) : seed_epoch;
    }

    // Whether a peer answered a request to unregister an observer: it did if
    // the request succeeded, and also if its supervision manager rejected the
    // observer handle (it didn't know it anymore). Any other error means that
    // the request, or its reply, didn't get through.
    bool peer_answered(hpx::future<void>& reply)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        reply.get(ec);
        return !ec || hpx::get_error(ec) == hpx::error::bad_parameter;
    }

    void unregister_observers(hpx::id_type const& peer_locality,
        hpx::id_type const& lifecycle_observer,
        hpx::id_type const& activity_observer)
    {
        if (lifecycle_observer)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::supervision::unregister_observer(
                hpx::launch::sync, peer_locality, lifecycle_observer, ec);
        }
        if (activity_observer)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            hpx::supervision::unregister_activity_observer(
                hpx::launch::sync, peer_locality, activity_observer, ec);
        }
    }

}    // namespace

namespace hpx::supervision::testing {

    hpx::id_type last_join_locality()
    {
        std::scoped_lock<hpx::spinlock> l(last_join_locality_mtx);
        return last_join_locality_target;
    }

    void set_evict_fenced_hook_for_testing(hpx::function<void()> hook)
    {
        evict_fenced_hook.set(HPX_MOVE(hook));
    }

    void set_lifecycle_mirror_hook_for_testing(hpx::function<void()> hook)
    {
        lifecycle_mirror_hook.set(HPX_MOVE(hook));
    }

    void set_evict_peer_hook_for_testing(hpx::function<void()> hook)
    {
        evict_peer_hook.set(HPX_MOVE(hook));
    }

    void set_lifecycle_observer_hook_for_testing(hpx::function<void()> hook)
    {
        lifecycle_observer_hook.set(HPX_MOVE(hook));
    }

    void set_evict_peer_wait_hook_for_testing(hpx::function<void()> hook)
    {
        evict_peer_wait_hook.set(HPX_MOVE(hook));
    }

    void set_join_hook_for_testing(hpx::function<void()> hook)
    {
        join_hook.set(HPX_MOVE(hook));
    }

    std::size_t evict_peers_waiting_for_mirrors_for_testing()
    {
        return evict_peers_waiting_for_mirrors.load();
    }
}    // namespace hpx::supervision::testing

namespace hpx::supervision {

    std::ostream& operator<<(std::ostream& strm, joined_peer const& peer)
    {
        return strm << peer.target << " (epoch " << peer.join_epoch << ")";
    }
}    // namespace hpx::supervision

namespace hpx::supervision::server {

    registry::registry() = default;

    registry::local_state_use::local_state_use(
        hpx::id_type const& peer_locality)
      : key_(local_state_key(peer_locality))
    {
        std::scoped_lock<hpx::util::spinlock> l(local_state_uses_mtx);
        ++local_state_uses[key_].count;
    }

    registry::local_state_use::~local_state_use()
    {
        release();
    }

    registry::local_state_use::rollback registry::local_state_use::release(
        bool const request_fence) noexcept
    {
        if (!active_)
        {
            return {};
        }
        active_ = false;

        std::scoped_lock<hpx::util::spinlock> l(local_state_uses_mtx);
        auto const it = local_state_uses.find(key_);
        HPX_ASSERT(it != local_state_uses.end());
        auto& users = it->second;
        if (joined_)
        {
            --users.joined;
        }
        if (request_fence && users.joined == 0)
        {
            users.fence_after_last = true;
        }
        if (--users.count != 0)
        {
            return {};
        }

        rollback const result{users.remove_after_last, users.fence_after_last};
        if (result.fence)
        {
            // New reservations can be made immediately, but their joins can
            // only read the shadow after this publication.
            users.fencing = true;
            users.fence_after_last = false;
            users.remove_after_last = false;
        }
        else if (!users.fencing)
        {
            local_state_uses.erase(it);
        }
        return result;
    }

    void registry::local_state_use::joined() noexcept
    {
        std::scoped_lock<hpx::util::spinlock> l(local_state_uses_mtx);
        auto const it = local_state_uses.find(key_);
        HPX_ASSERT(it != local_state_uses.end());
        ++it->second.joined;
        it->second.fence_after_last = false;
        joined_ = true;
    }

    bool registry::local_state_use::defer_removal(
        hpx::id_type const& peer_locality)
    {
        auto const key = local_state_key(peer_locality);

        std::scoped_lock<hpx::util::spinlock> l(local_state_uses_mtx);
        auto const it = local_state_uses.find(key);
        if (it == local_state_uses.end())
        {
            return false;
        }
        it->second.remove_after_last = true;
        return true;
    }

    // Register for lifecycle-event notifications published for the peer's
    // locality. Every event of the peer, its terminal event (completed or
    // failed) included, is mirrored onto peer_locality's local supervision
    // state at the same epoch (reusing the epoch reported by the notification
    // rather than inventing one), so that any local consumer consulting that
    // state (check_admission(), await_terminal(), ...) observes the peer's
    // state without having to talk to the peer's locality itself. The
    // observers registered for that local state are told about each change
    // as well (see the callback).
    // `peer_locality` and `generation` are captured by value rather than
    // looked up from `peers_` on every callback invocation: join() is
    // idempotent and never reassigns a peer's peer_locality once created (see
    // the re-join handling above), and `generation` identifies the entry the
    // observers are registered for, so neither can go stale.
    //
    // The entry's join_epoch is not captured: join()'s floor against the
    // peer's real epoch (see hpx::supervision::current_epoch()) only covers
    // what it can observe synchronously at join time, so a notification can
    // still arrive with an epoch strictly greater than the stored join_epoch
    // (e.g. the peer's real epoch advanced again between join()'s floor check
    // and this observer's registration), in which case the callback moves the
    // entry's join_epoch forward to match. The supervision manager may deliver
    // several notifications to this observer at the same time, so the callback
    // only ever reads and writes join_epoch on the entry, under `mtx_`.
    //
    // The callback takes `mtx_` twice, briefly and never across a call into
    // the supervision manager or a remote call: once before mirroring the
    // notification onto peer_locality's local state, to announce the mirroring
    // (peer_entry::mirrors_in_flight), and once after it, to record that it is
    // done (peer_entry::mirror_sequence), to apply the epoch correction above,
    // and to decide whether a terminal notification evicts the entry. It does
    // only if the notification is for the entry's join_epoch, so a terminal
    // event of an older epoch, delivered after the peer started a newer one,
    // does not evict the newer lifecycle. evict_fenced() relies on the
    // mirroring bookkeeping to tell whether a lifecycle transition was
    // mirrored between its terminal check and its removal (see there). A
    // notification for an entry that is no longer in `peers_` (it
    // was evicted, or left and joined again, which creates a new entry with a
    // new generation and observers of its own) is not mirrored at all, so it
    // cannot overwrite the tombstone an eviction left behind. The supervision
    // manager calls observers with its own lock released, so neither section
    // nests the two locks.
    std::pair<hpx::id_type, hpx::id_type> registry::register_observers(
        hpx::id_type const& peer_locality, std::uint64_t const generation,
        std::optional<std::uint64_t> const seed_epoch)
    {
        // Register for lifecycle-event notifications published for the
        // peer's locality. They are re-published onto peer_locality's local
        // supervision state (see below).
        auto observer = [peer_locality, generation, seed_epoch, this,
                            keep_alive = get_id()](hpx::supervision::
                                lifecycle_event_notification const&
                                    notification) {
            // join() installs this exact started state before exposing its
            // entry. Waiting for its own mirror during publication would
            // make two joining peers depend on their observer callbacks.
            if (notification.event == hpx::supervision::event::started &&
                seed_epoch == notification.epoch)
            {
                std::scoped_lock l(mtx_);
                auto const entry = peers_.find(peer_locality);
                if (entry != peers_.end() &&
                    entry->second.generation == generation &&
                    !entry->second.ready)
                    return true;
            }

            lifecycle_observer_hook.run();

            // Announce the mirroring below, unless the entry this observer
            // was registered for is gone already (see the comment on
            // register_observers() above).
            {
                std::scoped_lock<hpx::spinlock> l(mtx_);
                auto const it = peers_.find(peer_locality);
                if (it == peers_.end() || it->second.generation != generation)
                {
                    return true;
                }
                ++it->second.mirrors_in_flight;
            }

            // Whether the mirrored state latched a terminal event of the
            // notification's epoch, see below. Only then may a terminal
            // notification evict the entry: the state left behind as a
            // tombstone has to tell that the peer is gone.
            bool terminal_recorded = false;

            // Record that the mirroring is done, only once its result is
            // visible to query_state(), see evict_fenced().
            //
            // join()'s floor against the peer's real epoch (see the comment
            // on register_observers() above) only covers what could be
            // observed synchronously at join time; if this notification's
            // epoch has since moved strictly ahead of the stored peers_
            // entry's join_epoch, correct the entry forward to match, so
            // snapshot_peers()/leave()/evict_peer() do not keep keying off
            // a stale seed. Guarded to only ever move forward. The entry
            // may have been removed while this callback was mirroring (by
            // leave(), by evict_peer() for an earlier terminal
            // notification, or by a failed join()), in which case there is
            // nothing left to record. An evict_peer() waiting for the
            // mirrorings in flight to finish is woken once the last one
            // does.
            //
            // Returns the epoch to evict the entry at if this is a terminal
            // notification for the entry's (corrected) join_epoch, see the
            // comment on register_observers() above.
            auto const record_mirrored = [&]() {
                std::optional<std::uint64_t> evict_epoch;

                std::unique_lock l(mtx_);
                auto const it = peers_.find(peer_locality);
                if (it == peers_.end() || it->second.generation != generation)
                {
                    return evict_epoch;
                }

                peer_entry& entry = it->second;
                HPX_ASSERT(entry.mirrors_in_flight != 0);
                --entry.mirrors_in_flight;
                ++entry.mirror_sequence;

                if (notification.epoch > entry.join_epoch)
                {
                    entry.join_epoch = notification.epoch;
                }

                if (hpx::supervision::is_terminal(notification.event) &&
                    notification.epoch == entry.join_epoch && terminal_recorded)
                {
                    evict_epoch = entry.join_epoch;
                }

                if (entry.mirrors_in_flight == 0)
                {
                    cond_.notify_all(HPX_MOVE(l));
                }
                return evict_epoch;
            };

            // If mirroring throws, still record it, otherwise the entry
            // keeps a mirror in flight forever and evict_fenced() never
            // evicts it. Count it as mirrored as well: the local state may
            // have changed before the exception, so a concurrent
            // evict_fenced() has to back off. Don't evict on this path,
            // and don't let a failure to wake a waiting evict_peer()
            // escape the scope guard while unwinding.
            auto record_on_exit = hpx::experimental::scope_exit([&] {
                hpx::detail::try_catch_exception_ptr(
                    [&] { static_cast<void>(record_mirrored()); },
                    [](std::exception_ptr const&) {});
            });

            lifecycle_mirror_hook.run();

            // Mirror the peer's event onto this locality's state of the
            // peer, at the epoch it occurred in. If that state hasn't
            // reached the epoch yet (or is still "unknown"), open it with
            // event::started first: a new epoch must begin with started,
            // also if the peer joined mid-epoch.
            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const local_state =
                hpx::supervision::query_state(peer_locality, ec);

            // If the peer is this locality itself, the state written here
            // is the very state the notification came from: its observers
            // (this callback is one of them) were told already, and
            // notifying them again would never end.
            bool const mirrors_itself =
                hpx::naming::get_locality_id_from_id(peer_locality) ==
                hpx::get_locality_id();

            bool const opens_epoch = ec ||
                local_state.last_event == hpx::supervision::event::unknown ||
                local_state.epoch < notification.epoch;

            // Publishes one mirrored event. It is recorded before this
            // returns (evict_fenced() relies on it); the observers of the
            // mirrored state are notified in the background, so one that
            // doesn't answer holds up neither the mirroring of the peer's
            // later events nor its eviction. Events that open or end an
            // epoch reach every observer. The others are passed on as
            // heartbeats: the manager skips an observer that is still busy
            // only if the event repeats the current state.
            auto const publish_mirrored =
                [&](hpx::supervision::event const ev) {
                    hpx::error_code ec_publish(hpx::throwmode::lightweight);
                    auto const& manager =
                        hpx::supervision::get_supervision_manager();
                    if (mirrors_itself)
                    {
                        hpx::supervision::publish_event_no_notify(
                            peer_locality, ev, notification.epoch, ec_publish);
                    }
                    else if (opens_epoch || hpx::supervision::is_terminal(ev))
                    {
                        static_cast<void>(manager.publish_event_tracked(
                            peer_locality, ev, notification.epoch, ec_publish));
                    }
                    else
                    {
                        manager.publish_heartbeat(
                            peer_locality, ev, notification.epoch, ec_publish);
                    }
                };

            if (opens_epoch)
            {
                publish_mirrored(hpx::supervision::event::started);
            }

            // Fill in running if the mirrored state still lacks it. The
            // peer's completed may have overtaken its running (events
            // published synchronously aren't ordered against those
            // published in the background), and can't follow started. Its
            // suspending can follow neither started (the peer joined while
            // suspending) nor losing_locality (the peer was suspected). A
            // running that arrives later is refused after completed, and
            // applied after suspending, which may go back to running.
            bool const at_started = opens_epoch ||
                local_state.last_event == hpx::supervision::event::started;
            bool const suspected = !opens_epoch &&
                local_state.last_event ==
                    hpx::supervision::event::losing_locality;
            if ((notification.event == hpx::supervision::event::completed &&
                    at_started) ||
                (notification.event == hpx::supervision::event::suspending &&
                    (at_started || suspected)))
            {
                publish_mirrored(hpx::supervision::event::running);
            }

            // unless it was published above already
            if (!opens_epoch ||
                notification.event != hpx::supervision::event::started)
            {
                publish_mirrored(notification.event);
            }

            // A terminal notification evicts the entry only if the
            // mirrored state is terminal in its epoch now (it may have been
            // already, e.g. fenced): a publication that was refused must
            // not leave a non-terminal tombstone behind.
            if (hpx::supervision::is_terminal(notification.event))
            {
                hpx::error_code ec_check(hpx::throwmode::lightweight);
                auto const mirrored =
                    hpx::supervision::query_state(peer_locality, ec_check);
                terminal_recorded = !ec_check && !mirrored.ec &&
                    mirrored.epoch == notification.epoch &&
                    hpx::supervision::is_terminal(mirrored.last_event);
            }

            // The mirroring is done, record it, and decide whether it
            // evicts the entry.
            record_on_exit.release();
            auto const evict_epoch = record_mirrored();

            // Evict the peer if it has reached a terminal event, so peers_
            // does not grow without bound over the lifetime of a
            // long-running registry. Deferred via hpx::post() rather than
            // done inline here: the eviction unregisters this very
            // observer, which waits for its callbacks in flight to return,
            // this one included, and it may have to wait for other
            // mirrorings to finish first (see evict_peer()).
            if (evict_epoch)
            {
                // Preserve the mirrored terminal state just published above
                // as a tombstone (see cleanup_peer()): an admission check
                // racing against this eviction must keep observing the
                // fence rather than have it vanish once eviction runs.
                //
                // evict_peer() checks the generation and epoch again: a
                // newer notification may move the entry on to a new epoch
                // before it runs.
                hpx::post(&registry::evict_peer, this, peer_locality,
                    *evict_epoch, generation, keep_alive, true);
            }
            return true;
        };

        hpx::id_type activity_observer;
        hpx::id_type lifecycle_observer;

        hpx::detail::try_catch_exception_ptr(
            [&] {
                // Register ourselves as an observer of the peer's locality,
                // to mirror the peer's lifecycle events here.
                lifecycle_observer =
                    hpx::supervision::register_observer(hpx::launch::sync,
                        peer_locality, peer_locality, HPX_MOVE(observer));

                // Register for activity-state transitions of any target tracked
                // on the peer's locality (this includes the peer locality
                // itself). activity_notification carries an active/inactive
                // transition, not a lifecycle event, so it has no natural
                // mapping onto peer_locality's publish_event()-driven
                // terminal-latch state; it intentionally remains a no-op for
                // this task and is left for a later task to decide whether/how
                // activity transitions should feed into dispatch decisions.
                activity_observer =
                    hpx::supervision::register_activity_observer(launch::sync,
                        peer_locality,
                        [](activity_notification const&) { return true; });
            },
            [&](std::exception_ptr const& original) {
                // The activity-observer registration failed after the lifecycle
                // observer was registered successfully; unregister both again
                // so neither is leaked on the peer's locality.
                unregister_observers(
                    peer_locality, lifecycle_observer, activity_observer);

                std::rethrow_exception(original);
            });

        return std::make_pair(lifecycle_observer, activity_observer);
    }

    std::optional<joined_peer> registry::reserve_ownership(
        hpx::id_type const& peer_locality)
    {
        std::unique_lock l(mtx_);
        for (;;)
        {
            // Reserve ownership of peer_locality before performing any of the
            // remote registration calls below, so that concurrent join() calls
            // for the same peer cannot register duplicate observers. If an
            // entry already exists, this either means it is fully joined (ready
            // == true, in which case its shadow is returned immediately) or
            // that another call is still in the process of joining it.
            auto const [it, inserted] =
                peers_.try_emplace(peer_locality, peer_locality);
            if (inserted)
            {
                it->second.generation = ++next_generation_;
                break;
            }

            if (it->second.ready)
            {
                // This call holds a reference to the entry from now on, which
                // its caller releases with leave() (see peer_entry::joins).
                ++it->second.joins;
                return joined_peer{.target = it->second.peer_locality,
                    .join_epoch = it->second.join_epoch,
                    .generation = it->second.generation};
            }

            // Another call already reserved this peer; wait for it to
            // either publish the joined entry or release the reservation
            // (on failure), then retry.
            cond_.wait(l);
        }

        return {};
    }

    joined_peer registry::join(hpx::id_type const& peer_locality)
    {
        if (!hpx::naming::is_locality(peer_locality))
        {
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "hpx::supervision::server::registry::join",
                "The id passed as peer_locality is not representing a "
                "locality");
        }

        // A locality that is leaving (or has left, until it is initialized
        // again) joins no peers anymore: a join registers observers with the
        // peer, which then sends notifications here that nobody needs
        // anymore. A peer that is leaving refuses the registrations below
        // with the same error, see hpx::supervision::finalize(): the join
        // fails, and the callers (fan_out_join()) drop the peer, as they do
        // for every peer that couldn't be joined.
        if (hpx::supervision::detail::refuses_joins())
        {
            HPX_THROW_EXCEPTION(hpx::error::service_unavailable,
                "hpx::supervision::server::registry::join",
                "locality {} does not join peers anymore: it is leaving "
                "(hpx::supervision::finalize() was called)",
                hpx::get_locality_id());
        }

        // Reserve ownership of peer_locality before performing any of
        // the remote registration calls.
        std::optional<joined_peer> existing = reserve_ownership(peer_locality);

        {
            std::scoped_lock<hpx::spinlock> l(last_join_locality_mtx);
            last_join_locality_target =
                existing ? existing->target : peer_locality;
        }

        if (existing)
        {
            // Reflect the peer_locality originally recorded for this entry by
            // the join() call that created it, not necessarily the one passed
            // to this call.
            return *HPX_MOVE(existing);
        }

        hpx::id_type lifecycle_observer;
        hpx::id_type activity_observer;

        // set in the try block below, so that a failure releases the
        // reservation
        // Until the seed has been read this attempt has no state to undo.
        local_seed seed{.publish_started = false};
        std::uint64_t join_epoch = 0;

        // the generation of the entry reserve_ownership() created, returned
        // in the joined_peer, so that the caller's leave() finds this entry
        std::uint64_t generation = 0;

        hpx::detail::try_catch_exception_ptr(
            [&] {
                // join() must not rely solely on a future notification to
                // establish the peer's started state (see the observer
                // registered in register_observers()).
                seed = seed_from_local_state(peer_locality);
                join_epoch = reported_join_epoch(peer_locality, seed.epoch);

                {
                    std::scoped_lock<hpx::spinlock> l(mtx_);
                    peer_entry& entry = peers_.at(peer_locality);
                    entry.join_epoch = join_epoch;
                    generation = entry.generation;
                }

                join_hook.run();

                // Register for lifecycle-event notifications published for the
                // peer's locality. The observer compares notifications against
                // the join_epoch recorded in `peers_` above (see
                // register_observers()).
                std::tie(lifecycle_observer, activity_observer) =
                    register_observers(peer_locality, generation,
                        seed.publish_started ? std::optional{seed.epoch} :
                                               std::nullopt);

                // A peer may refuse new observers during shutdown. Only seed
                // its lifecycle once both registrations have succeeded.
                if (seed.publish_started)
                {
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    auto const result = hpx::supervision::publish_event(
                        hpx::launch::sync, peer_locality, peer_locality,
                        hpx::supervision::event::started, seed.epoch, ec);
                    if (ec ||
                        result != hpx::supervision::publish_result::applied)
                    {
                        // Another join may have started the peer while we
                        // registered. Reuse a live epoch, but do not report
                        // success for a peer that still has no active state.
                        auto const state = hpx::supervision::query_state(
                            hpx::launch::sync, peer_locality, peer_locality);
                        if (state.last_event ==
                                hpx::supervision::event::unknown ||
                            hpx::supervision::is_terminal(state.last_event) ||
                            state.epoch < seed.epoch)
                        {
                            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                                "registry::join",
                                "peer refused its started event");
                        }
                        join_epoch = (std::max) (join_epoch, state.epoch);
                    }
                }

                // Seed the local shadow before returning. A notification that
                // already mirrored a later event is preserved by the state machine.
                if (seed.publish_started &&
                    hpx::naming::get_locality_id_from_id(peer_locality) !=
                        hpx::get_locality_id())
                {
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    static_cast<void>(
                        hpx::supervision::get_supervision_manager()
                            .publish_event_tracked(peer_locality,
                                hpx::supervision::event::started, seed.epoch,
                                ec));
                }
            },
            [&](std::exception_ptr const& e) {
                // register_observers cleans up a partial registration. If
                // publication itself threw after registration, both handles
                // now belong to us and must be unregistered.
                if (lifecycle_observer || activity_observer)
                {
                    unregister_observers(
                        peer_locality, lifecycle_observer, activity_observer);
                }

                // Undo what the join did to this locality's state of the peer
                // before releasing the reservation, so a concurrent join()
                // for the same peer cannot have its freshly published state
                // fenced by this failed attempt. Undoing may fail as well
                // (recording the loss allocates): the reservation is
                // released all the same, and the join's own error is the one
                // passed on.
                //
                // The state is removed below if this join has created it. A
                // record that was there before stays: it was not created by
                // this attempt (a kept terminal record of an earlier peer, its
                // observers and waiters), and a peer that refuses the join (it
                // is leaving, see hpx::supervision::finalize()) must not erase
                // it.
                bool remove_state = seed.publish_started && !seed.had_record;
                try
                {
                    // This join doesn't use the state anymore, others may. A
                    // registry that left the peer meanwhile has kept the state
                    // for this join, see cleanup_peer().
                    local_state_use::rollback cleanup;
                    {
                        std::scoped_lock<hpx::spinlock> l(mtx_);
                        cleanup = peers_.at(peer_locality)
                                      .state_use.release(seed.publish_started &&
                                          seed.over_tombstone);
                    }
                    remove_state = remove_state || cleanup.remove;
                    if (cleanup.fence)
                    {
                        undo_failed_join(peer_locality);
                    }
                }
                catch (...)
                {
                    LRT_(warning).format(
                        "registry::join: undoing the failed join of {} "
                        "failed: {}",
                        peer_locality,
                        hpx::get_error_what(std::current_exception()));
                }

                // Only now release the reservation made by reserve_ownership()
                // above, so a concurrent join() for the same peer, waiting in
                // cond_.wait(l), is not left hanging forever.
                {
                    std::unique_lock l(mtx_);
                    peers_.erase(peer_locality);
                    cond_.notify_all(HPX_MOVE(l));
                }

                // Remove the state only now that the reservation is released:
                // removing it waits for the activity observers, and one of
                // them may join the same peer. Another join may use the state
                // by now, its registry removes it then.
                try
                {
                    if (remove_state &&
                        !local_state_use::defer_removal(peer_locality))
                    {
                        remove_local_state(peer_locality);
                    }
                }
                catch (...)
                {
                    LRT_(warning).format(
                        "registry::join: removing the state of {} after its "
                        "failed join failed: {}",
                        peer_locality,
                        hpx::get_error_what(std::current_exception()));
                }

                std::rethrow_exception(e);
            });

        bool need_cleanup = false;
        bool preserve_terminal_state = false;

        {
            std::unique_lock l(mtx_);
            peer_entry& entry = peers_.at(peer_locality);
            HPX_ASSERT(!entry.ready);
            HPX_ASSERT(entry.peer_locality == peer_locality);

            // A terminal notification that arrived while the observers were
            // being registered left an eviction pending (see evict_peer()). A
            // newer notification still being mirrored may already have made
            // the peer active again without having moved join_epoch forward
            // yet, so wait for the mirrorings in flight to finish before
            // deciding below. Nothing else removes an entry that is not ready
            // yet, so `entry` stays valid while waiting.
            while (entry.evict_pending && entry.mirrors_in_flight != 0)
            {
                cond_.wait(l);
            }

            entry.lifecycle_observer = lifecycle_observer;
            entry.activity_observer = activity_observer;

            // The lifecycle observer may already have moved join_epoch forward
            // to a newer epoch it mirrored while the observers were being
            // registered (see register_observers()). Keep that, otherwise a
            // late terminal notification for the older epoch could still evict
            // the peer.
            if (entry.join_epoch < join_epoch)
            {
                entry.join_epoch = join_epoch;
            }
            join_epoch = entry.join_epoch;
            entry.state_use.joined();
            entry.ready = true;

            // the reference of this join() (see peer_entry::joins)
            entry.joins = 1;

            // Only carry out the pending eviction if the peer did not move on
            // to a newer epoch since it was requested. If it did, drop it, so
            // snapshot_peers() lists the peer again.
            if (entry.evict_pending &&
                entry.join_epoch != entry.evict_pending_epoch)
            {
                entry.evict_pending = false;
            }

            if (entry.evict_pending)
            {
                preserve_terminal_state = entry.evict_preserve_terminal_state;
                peers_.erase(peer_locality);
                need_cleanup = true;
            }
            cond_.notify_all(HPX_MOVE(l));
        }

        if (need_cleanup)
        {
            cleanup_peer(peer_locality, lifecycle_observer, activity_observer,
                preserve_terminal_state);
        }
        return {.target = peer_locality,
            .join_epoch = join_epoch,
            .generation = generation};
    }

    // Publish the terminal state before admitting a new seed. Loss handlers
    // may reenter the registry and run only after this guard is released.
    static std::optional<std::uint64_t> fence_failed_shadow(
        hpx::id_type const& peer_locality)
    {
        auto const finish = hpx::experimental::scope_exit([&] {
            auto const key = local_state_key(peer_locality);
            {
                std::scoped_lock<hpx::util::spinlock> l(local_state_uses_mtx);
                auto const it = local_state_uses.find(key);
                HPX_ASSERT(it != local_state_uses.end() && it->second.fencing);
                it->second.fencing = false;
                if (it->second.count == 0)
                {
                    local_state_uses.erase(it);
                }
            }
            local_fence_finished.notify_all();
        });
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const shadow = hpx::supervision::query_state(peer_locality, ec);
        if (ec || shadow.last_event == hpx::supervision::event::unknown ||
            hpx::supervision::is_terminal(shadow.last_event))
        {
            return {};
        }

        // Without the tombstone, the peer's epochs would start over and
        // dispatch to it would be admitted again. An observer may have
        // mirrored a newer epoch before it was unregistered, so fence
        // that epoch. The peer may still be reachable by other localities:
        // publishing failed on the peer would fence it for them as well.
        // An observer may be waiting on a call that locality_lost()
        // completes, so the publication must not wait for observers.
        auto const epoch = shadow.epoch;
        auto const result =
            hpx::supervision::get_supervision_manager()
                .publish_event_tracked(peer_locality,
                    hpx::supervision::event::failed, epoch, ec, true)
                .result;
        if (!ec && result == hpx::supervision::publish_result::applied)
        {
            return epoch;
        }
        return {};
    }

    void registry::undo_failed_join(hpx::id_type const& peer_locality)
    {
        [[maybe_unused]] auto const fenced_epoch =
            fence_failed_shadow(peer_locality);
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        if (fenced_epoch && naming::is_locality(peer_locality))
        {
            hpx::parcelset::detail::locality_lost(
                naming::get_locality_id_from_id(peer_locality), *fenced_epoch);
        }
#endif
    }

    // Implementation note: iterates peers_ under mtx_ and copies out the
    // peer_locality/join_epoch fields for entries that are fully joined and not
    // pending eviction, deliberately omitting the ready/ evict_pending
    // bookkeeping fields from the returned view.
    std::vector<peer_snapshot> registry::snapshot_peers() const
    {
        std::scoped_lock<hpx::spinlock> l(mtx_);

        std::vector<peer_snapshot> result;
        result.reserve(peers_.size());
        for (auto const& [peer_locality, entry] : peers_)
        {
            if (entry.ready && !entry.evict_pending)
            {
                result.push_back(peer_snapshot{.peer_locality = peer_locality,
                    .join_epoch = entry.join_epoch,
                    .generation = entry.generation});
            }
        }
        return result;
    }

    void registry::leave(
        hpx::id_type const& peer_locality, std::uint64_t const generation)
    {
        // A graceful leave has nothing to fence against, so it forgets
        // peer_locality's local supervision state immediately (contrast with
        // the terminal-notification call site in register_observers(), which
        // passes true), unless that state is terminal: it stays as the
        // tombstone then, see cleanup_peer(). It passes no join epoch: the
        // entry its join holds may have moved on to a newer one since.
        evict_peer(
            peer_locality, std::nullopt, generation, hpx::invalid_id, false);
    }

    void registry::evict_fenced(
        hpx::id_type const& peer_locality, std::uint64_t const generation)
    {
        // generation identifies the entry the caller saw. A peer that was left
        // and joined again since then has a new entry, even if its join_epoch
        // is the same. The entry the caller saw was ready, and an entry never
        // stops being ready, so there's no join in progress to defer to
        // (unlike in evict_peer()).
        auto const find_entry = [&]() {
            auto it = peers_.find(peer_locality);
            if (it != peers_.end() && it->second.generation != generation)
            {
                it = peers_.end();
            }
            return it;
        };

        // A peer that came back with a new epoch since the caller saw it
        // fenced is no longer terminal, don't evict it. Its lifecycle observer
        // may be mirroring that new epoch right now, so remember how many
        // notifications were mirrored before checking for a terminal state,
        // and only evict if none was mirrored, or being mirrored, in between
        // (see peer_entry::mirror_sequence). If one was, back off: the state
        // the check saw may already be superseded, and failure detection calls
        // this again on its next sweep if the state is still terminal by then.
        // No lock is held across query_state().
        std::uint64_t mirror_sequence = 0;
        {
            std::scoped_lock<hpx::spinlock> l(mtx_);
            auto const it = find_entry();
            if (it == peers_.end() || it->second.mirrors_in_flight != 0)
            {
                return;
            }
            mirror_sequence = it->second.mirror_sequence;
        }

        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(peer_locality, ec);
        if (ec || !hpx::supervision::is_terminal(state.last_event))
        {
            return;
        }

        evict_fenced_hook.run();

        // The mirroring bookkeeping only sees a lifecycle transition once its
        // observer runs. The local state of a peer this registry does not
        // exclusively mirror (a registry that joined its own locality, or
        // several registries on this locality joining the same peer) can
        // change before that, so check the state again: a transition that
        // changed it since the check above backs this call off, even if its
        // observer has not run yet. Every publication applied to the local
        // state changes its epoch or its event sequence number.
        {
            hpx::error_code ec_recheck(hpx::throwmode::lightweight);
            auto const current_state =
                hpx::supervision::query_state(peer_locality, ec_recheck);
            if (ec_recheck || current_state.epoch != state.epoch ||
                current_state.event_sequence_number !=
                    state.event_sequence_number ||
                current_state.last_event != state.last_event)
            {
                return;
            }
        }

        hpx::id_type lifecycle_observer;
        hpx::id_type activity_observer;

        {
            std::unique_lock l(mtx_);

            // Once the entry is erased below, a notification its lifecycle
            // observer receives before cleanup_peer() unregisters it is no
            // longer mirrored (see register_observers()), so the tombstone
            // stays in place and the peer has to join again to be monitored.
            // That includes a transition that changed the local state after
            // the second check above, but whose observer had not announced a
            // mirroring yet: it overlaps this call and is treated as if it
            // happened after the removal.
            auto const it = find_entry();
            if (it == peers_.end() || it->second.mirrors_in_flight != 0 ||
                it->second.mirror_sequence != mirror_sequence)
            {
                return;
            }

            lifecycle_observer = it->second.lifecycle_observer;
            activity_observer = it->second.activity_observer;

            peers_.erase(it);

            cond_.notify_all(HPX_MOVE(l));
        }

        // The peer never reported its terminal event, the fence exists only
        // locally, so keep it as a tombstone, same as for a terminal event the
        // peer did report (see register_observers()).
        //
        // A peer that completed removed its registry name itself, in its own
        // finalize(), and may have registered it again since. A peer that
        // failed (was fenced) may be lost, see cleanup_failed_peer().
        if (state.last_event == hpx::supervision::event::failed)
        {
            cleanup_failed_peer(
                peer_locality, lifecycle_observer, activity_observer);
        }
        else
        {
            cleanup_peer(
                peer_locality, lifecycle_observer, activity_observer, true);
        }
    }

    void registry::cleanup_failed_peer(hpx::id_type const& peer_locality,
        hpx::id_type const& lifecycle_observer,
        hpx::id_type const& activity_observer)
    {
        // The fence is the judgment of this locality only: the peer stopped
        // answering here, it may still be alive (it was slow, or only the
        // connection to this locality broke). Its registry name, though, is
        // seen by all localities. So it is removed only if the peer doesn't
        // answer the requests that unregister this registry's observers on
        // its locality either, which have to be sent anyway: a peer that
        // answers them is alive, and other localities may still discover and
        // join it.
        //
        // Nobody waits for the replies, the decision is taken once they
        // arrived. A peer that crashed makes them fail right away. One that
        // hangs with its connections still open may never answer, its name
        // is left alone then: it isn't known to be lost, and other localities
        // give up joining it after their discovery timeout.
        //
        // A failed request doesn't prove that the peer is lost, though: if
        // only the connection between this locality and the peer broke, the
        // requests fail as well, and the name of a live peer is removed. The
        // peer repairs that itself: its heartbeat binds its name again when
        // it finds it missing (see repair_registry_name() in
        // dispatch_api.cpp). A peer that is really lost has no heartbeat
        // anymore, so its name stays removed.
        std::vector<hpx::future<void>> replies;
        replies.reserve(2);

        hpx::detail::try_catch_exception_ptr(
            [&] {
                if (lifecycle_observer)
                {
                    replies.push_back(hpx::supervision::unregister_observer(
                        peer_locality, lifecycle_observer));
                }
                if (activity_observer)
                {
                    replies.push_back(
                        hpx::supervision::unregister_activity_observer(
                            peer_locality, activity_observer));
                }
            },
            [&](std::exception_ptr const& e) {
                // Only thrown for invalid arguments, i.e. before anything was
                // sent: there is nothing to learn about the peer then.
                LRT_(debug).format(
                    "supervision registry: unregistering the observers on "
                    "the fenced locality {} failed: {}",
                    hpx::naming::get_locality_id_from_id(peer_locality),
                    hpx::get_error_what(e));
            });

        if (replies.empty())
        {
            return;
        }

        // Runs inline on the thread that completes the last reply, it only
        // sends the request that removes the name, without waiting for it.
        // The returned future is dropped: this is fire-and-forget.
        [[maybe_unused]] auto f =
            hpx::when_all(HPX_MOVE(replies))
                .then(hpx::launch::sync, [peer_locality](auto&& all) {
                    auto results = all.get();
                    if (std::ranges::none_of(results, &peer_answered))
                    {
                        unregister_lost_peer_name(peer_locality);
                    }
                });
    }

    void registry::unregister_lost_peer_name(hpx::id_type const& peer_locality)
    {
        // A registry may join its own locality; that locality is not lost as
        // long as this code runs, and its name belongs to the live registry.
        std::uint32_t const peer_locality_id =
            hpx::naming::get_locality_id_from_id(peer_locality);
        if (peer_locality_id == hpx::get_locality_id())
        {
            return;
        }

        // The name is kept by locality 0 (see registry_name()), which stays
        // reachable, so this neither waits for nor sends anything to the lost
        // peer itself. Every locality that fenced the peer does this, and all
        // but the first attempt fail because the name is gone already, as
        // does an attempt for a peer that never registered its name. All of
        // that is harmless, so the outcome is ignored and nobody waits for it.
        //
        // Removing the name hands its global reference back, and dropping
        // that releases the credits it held: a decrement_credit request
        // posted (fire-and-forget) to the AGAS service on the lost locality.
        // Sending it fails like any parcel to a lost locality does, without
        // leaving a thread behind that waits for a reply.
        //
        // Locality 0 would be the natural single owner of this cleanup, as it
        // keeps the name, but it only learns about the loss if it
        // supervises the peer itself. Doing it here instead covers every
        // locality that does supervise the peer.
        //
        // The removal is by name, so it may also remove a binding the peer
        // made after this locality fenced it: a peer that was only cut off
        // from this locality (see cleanup_failed_peer()), or one that
        // finalized and initialized again before this request arrived. The
        // peer's heartbeat binds the name again within about one heartbeat
        // interval (see repair_registry_name() in dispatch_api.cpp), so this
        // only hides a live peer from discovery for that long. A registry
        // whose name was registered without hpx::supervision::init() has no
        // heartbeat, its name stays removed; removing only the binding of the
        // lost registry needs a conditional unbind in AGAS (#8761).
        //
        // Starting the request may throw (e.g. while the runtime is shutting
        // down). That is best effort as well: it is logged, not propagated.
        hpx::detail::try_catch_exception_ptr(
            [&] {
                // the returned future is dropped: this is fire-and-forget
                [[maybe_unused]] auto f = hpx::agas::unregister_name(
                    hpx::supervision::registry_name(peer_locality_id));
            },
            [&](std::exception_ptr const& e) {
                LRT_(debug).format(
                    "supervision registry: unregistering the name of the "
                    "lost locality {} failed: {}",
                    peer_locality_id, hpx::get_error_what(e));
            });
    }

    void registry::evict_peer(hpx::id_type const& peer_locality,
        std::optional<std::uint64_t> const join_epoch,
        std::uint64_t const generation,
        [[maybe_unused]] hpx::id_type keep_alive,
        bool const preserve_terminal_state)
    {
        evict_peer_hook.run();

        hpx::id_type lifecycle_observer;
        hpx::id_type activity_observer;

        {
            std::unique_lock l(mtx_);

            auto it = peers_.end();
            for (;;)
            {
                it = peers_.find(peer_locality);

                // The entry may already be gone (a racing eviction for the same
                // peer, e.g. a duplicate terminal notification) or may now
                // refer to a different, freshly re-joined peer (if the peer was
                // re-joined after the terminal notification fired but before
                // this deferred task ran, possibly at the same join_epoch);
                // only evict it if it is still the very entry this call was
                // issued for. (The same holds for a leave(): its join's entry
                // is gone if the peer was evicted, or left and joined again.)
                if (it == peers_.end() || it->second.generation != generation)
                {
                    return;
                }

                // A terminal notification only evicts the lifecycle it was
                // published for, so it backs off once the entry moved on to a
                // newer epoch, also while it waited below. A leave() passes no
                // epoch: it releases its join's reference to this entry,
                // whatever epoch the entry is at now, e.g. for fan_out_join()
                // retracting a timed-out join.
                if (join_epoch && it->second.join_epoch != *join_epoch)
                {
                    return;
                }

                // join() carries out the eviction once it completes, if the
                // peer is still at join_epoch by then. (A leave() never gets
                // here: its join returned the generation only once the entry
                // was ready, and an entry never stops being ready.)
                if (!it->second.ready)
                {
                    HPX_ASSERT(join_epoch);
                    if (join_epoch)
                    {
                        it->second.evict_pending = true;
                        it->second.evict_pending_epoch = *join_epoch;
                        it->second.evict_preserve_terminal_state =
                            preserve_terminal_state;
                    }
                    return;
                }

                // A leave() only releases its own reference while other joins
                // of this entry still hold theirs (see peer_entry::joins). It
                // returns at once, or removes the entry below, so it releases
                // at most one reference, also after waiting.
                if (!join_epoch && it->second.joins > 1)
                {
                    --it->second.joins;
                    return;
                }

                // A notification still being mirrored may already have made
                // the peer active again at a newer epoch without having moved
                // join_epoch forward yet (see register_observers()). Wait for
                // the mirrorings in flight to finish, then check again.
                if (it->second.mirrors_in_flight == 0)
                {
                    break;
                }

                ++evict_peers_waiting_for_mirrors;
                cond_.wait(l);

                // The loop looks the entry up again, so the lock can be
                // released while the testing hook runs. Only count the wait
                // as finished once the lock is held again: from there it is
                // held until this call decided below or waits again, so a test
                // that sees the count drop and then takes the lock sees that
                // decision.
                l.unlock();
                evict_peer_wait_hook.run();
                l.lock();

                --evict_peers_waiting_for_mirrors;
            }

            lifecycle_observer = it->second.lifecycle_observer;
            activity_observer = it->second.activity_observer;

            peers_.erase(it);

            cond_.notify_all(HPX_MOVE(l));
        }

        cleanup_peer(peer_locality, lifecycle_observer, activity_observer,
            preserve_terminal_state);
    }

    void registry::cleanup_peer(hpx::id_type const& peer_locality,
        hpx::id_type const& lifecycle_observer,
        hpx::id_type const& activity_observer,
        bool const preserve_terminal_state)
    {
        // The part on this locality comes first, and is done once this
        // returns: a caller that waits for an eviction (finalize() waits for
        // the leaves of its cycle) knows that the peer's local state is in its
        // final shape then. That state is shared by all registries on this
        // locality, so a removal that came later could take away the state of
        // a join of the same peer by another registry, e.g. by the next init()
        // cycle. The entry is gone already, so a notification its observers
        // receive meanwhile isn't mirrored anymore (see register_observers()).
        //
        // Drop peer_locality's local supervision state now that the peer has
        // been evicted, unless it was last mirrored to a terminal event (see
        // register_observers()): in that case leave it in place as a tombstone
        // so a check_admission()/await_terminal() call racing against this
        // eviction still observes the fence instead of it reverting to
        // "unknown". A later join() re-seeding this locality with a fresh epoch
        // overwrites the tombstone naturally.
        //
        // A terminal state stays also if the caller didn't ask for it (a
        // leave()): the epochs of a locality only go up as long as its
        // tombstone stays, a later join() continues from it. Code that tells
        // a loss of an old epoch from a later one relies on it (the record of
        // lost localities, see parcelset::detail::locality_lost).
        //
        // The state stays as well while another registry on this locality has
        // joined the peer, or is joining it: removing it would reset that
        // registry's view of the peer, and drop the observers and waiters
        // registered for the state. The last one that uses it removes it then,
        // also if its join fails. The entry this is called for was removed
        // before: if several registries leave at the same time, the last one
        // sees that nobody else uses the state.
        if (!preserve_terminal_state &&
            !local_state_use::defer_removal(peer_locality))
        {
            remove_local_state(peer_locality);
        }

        // Then unregister the observers on the peer's locality, without
        // waiting for the replies: a peer that is gone may not answer for a
        // long time, and nothing here depends on them. (The futures are
        // dropped, an error, e.g. of a peer that is gone, is of no interest.)
        hpx::detail::try_catch_exception_ptr(
            [&] {
                if (lifecycle_observer)
                {
                    [[maybe_unused]] auto f =
                        hpx::supervision::unregister_observer(
                            peer_locality, lifecycle_observer);
                }
                if (activity_observer)
                {
                    [[maybe_unused]] auto f =
                        hpx::supervision::unregister_activity_observer(
                            peer_locality, activity_observer);
                }
            },
            [&](std::exception_ptr const& e) {
                // Only thrown for invalid arguments, i.e. before anything was
                // sent.
                LRT_(debug).format(
                    "supervision registry: unregistering the observers on "
                    "locality {} failed: {}",
                    hpx::naming::get_locality_id_from_id(peer_locality),
                    hpx::get_error_what(e));
            });
    }
}    // namespace hpx::supervision::server

#include <hpx/config/warnings_suffix.hpp>
