//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/actions_base.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/tracing.hpp>

#include <hpx/supervision_dispatch/export_definitions.hpp>
#include <hpx/supervision_dispatch/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::supervision {

    /// \brief Pairs the two values a caller obtains from a successful
    ///        \c registry::join() and needs to perform a fenced dispatch.
    ///
    /// \see dispatch_work()
    /// \see server::registry::join()
    struct joined_peer
    {
        /// \brief The real, colocatable destination for the wrapped action.
        ///
        /// The peer's locality id (i.e. \c peer_locality, the value
        /// originally passed into \c registry::join()). Forwarded to
        /// \c hpx::colocated() and used as the destination of
        /// \c hpx::sync(act, target, ts...) inside \c dispatch_work().
        hpx::id_type target;

        /// \brief The epoch at which this peer was joined.
        ///
        /// Recorded by \c registry::join(), and needed by
        /// hpx::supervision::register_observer() and dispatch_work(). The
        /// peer's epoch can move on while it stays joined (a peer that
        /// starts a new lifecycle keeps its registry entry), so it doesn't
        /// identify the join: \c generation does.
        std::uint64_t join_epoch = 0;

        /// \brief The registry entry this join holds a reference to, see
        ///        server::peer_snapshot::generation.
        ///
        /// A later \c registry::leave() releases the reference on this very
        /// entry, whatever epoch the peer is at by then. A peer that was left
        /// and joined again has a new entry, so a leave() left over from an
        /// earlier join can't release a reference of the new one.
        std::uint64_t generation = 0;
    };

    inline bool operator==(
        joined_peer const& lhs, joined_peer const& rhs) noexcept
    {
        return lhs.target == rhs.target && lhs.join_epoch == rhs.join_epoch &&
            lhs.generation == rhs.generation;
    }
    inline bool operator!=(
        joined_peer const& lhs, joined_peer const& rhs) noexcept
    {
        return !(lhs == rhs);
    }

    HPX_SUPERVISION_DISPATCH_EXPORT std::ostream& operator<<(
        std::ostream& strm, joined_peer const& peer);
}    // namespace hpx::supervision

namespace hpx::supervision::server {

    class HPX_SUPERVISION_DISPATCH_EXPORT registry;

    ///////////////////////////////////////////////////////////////////////////
    /// Plain-data view of a single joined peer, safe to hand out to
    /// callers outside the registry (unlike peer_entry, does not expose
    /// the ready/evict_pending bookkeeping used internally to coordinate
    /// concurrent join()/evict_peer() calls).
    struct peer_snapshot
    {
        /// The peer locality this entry was joined against.
        hpx::id_type peer_locality;

        /// The epoch at which \c peer_locality was joined.
        std::uint64_t join_epoch;

        /// Identifies this particular registry entry. A peer that is left and
        /// joined again gets a new one, even if its \c join_epoch is the
        /// same. See registry::evict_fenced().
        std::uint64_t generation;
    };

    /// Server component managing discovered supervision peers.
    class registry : public hpx::components::component_base<registry>
    {
    public:
        registry();

        /// Joins a peer locality and creates or reuses its local supervision
        /// state.
        ///
        /// A peer that is joined already, by an earlier join(), by the
        /// discovery pass of hpx::supervision::init(), or by
        /// init_params::auto_join, is not joined again: the call returns the
        /// joined_peer of that join, with its join epoch. A join of the peer
        /// still in progress is waited for. So a caller that starts a locality
        /// while the application runs can call join() to learn when that
        /// locality is supervised, and to get the join epoch it needs for
        /// hpx::supervision::register_observer(), also if auto_join joins it
        /// as well.
        ///
        /// Every join() holds a reference to the peer's entry, which the
        /// caller releases with leave() (see leave()).
        ///
        /// \param peer_locality The peer locality to observe.
        joined_peer join(hpx::id_type const& peer_locality);

        /// \cond NOINTERNAL
        struct join_action
          : hpx::actions::make_action_t<decltype(&registry::join),
                &registry::join, join_action>
        {
        };
        /// \endcond

        /// Returns a point-in-time snapshot of all fully joined, non-evicting
        /// peers.
        ///
        /// Intended for a future failure-detection poller (or other local
        /// consumers) that needs a stable, lock-safe list of peers to iterate
        /// over without reaching into \c peers_ directly. Entries mid-join
        /// (ready == false) or already scheduled for eviction (evict_pending ==
        /// true) are excluded, so a poller never observes a half-registered or
        /// torn-down peer.
        ///
        /// \return A snapshot of every peer entry with \c ready == true and
        ///         \c evict_pending == false at the time of the call.
        std::vector<peer_snapshot> snapshot_peers() const;

        /// \cond NOINTERNAL
        struct snapshot_peers_action
          : hpx::actions::make_action_t<decltype(&registry::snapshot_peers),
                &registry::snapshot_peers, snapshot_peers_action>
        {
        };
        /// \endcond

        /// Removes a previously joined peer.
        ///
        /// Every join() that returned the peer's entry holds a reference to
        /// it, and each leave() releases one: the entry is removed only when
        /// the last of them leaves. Two parties that join the same peer
        /// independently, e.g. discovery and init_params::auto_join, therefore
        /// can't remove each other's join. A terminal notification and
        /// evict_fenced() remove the entry regardless of its references.
        ///
        /// All registries on this locality share its local supervision state of
        /// the peer. Removing the entry removes that state only if no other
        /// registry on this locality has joined the peer.
        ///
        /// The entry is identified by its generation, not by the join epoch:
        /// a peer that started a new lifecycle since it was joined keeps its
        /// entry, at a newer epoch, and its joins still hold it.
        ///
        /// \param peer_locality The peer locality to leave.
        /// \param generation The joined_peer::generation the corresponding
        ///        join() returned. If \p peer_locality has since been evicted,
        ///        or left and joined again (which creates a new entry), this
        ///        call is a no-op.
        void leave(hpx::id_type const& peer_locality, std::uint64_t generation);

        /// \cond NOINTERNAL
        struct leave_action
          : hpx::actions::make_action_t<decltype(&registry::leave),
                &registry::leave, leave_action>
        {
        };
        /// \endcond

        /// Removes a joined peer whose local supervision state has latched a
        /// terminal event without the peer itself reporting one, i.e. one
        /// that failure detection fenced. The terminal state is left in place
        /// as a tombstone (see cleanup_peer()), so the peer stays fenced.
        ///
        /// Ordering with the peer's lifecycle notifications: the terminal
        /// check and the removal are validated against the entry's
        /// lifecycle mirroring (see peer_entry::mirror_sequence), so exactly
        /// one of the following holds for every notification the entry's
        /// lifecycle observer receives:
        ///   - its mirrored state is visible to the terminal check, so a peer
        ///     that came back with a newer, non-terminal epoch is not
        ///     evicted;
        ///   - it was in flight or finished between the terminal check and
        ///     the removal, in which case this call backs off without
        ///     evicting anything (the next failure-detection sweep calls it
        ///     again if the state is still terminal by then);
        ///   - it arrived after the removal, in which case it is not mirrored
        ///     at all, so the tombstone stays in place and the peer has to
        ///     join again to be monitored, as after any other eviction.
        ///
        /// The local state can also change before the lifecycle observer
        /// runs: a registry that joined its own locality shares that state
        /// with the peer's own lifecycle events, and several registries on
        /// one locality joining the same peer share it with each other's
        /// mirroring. To cover that, the local state is queried a second time
        /// after the terminal check, and the entry is removed only if it is
        /// still the state the terminal check saw (same epoch, event sequence
        /// number, and event). So for every change of the local state whose
        /// observer has not announced a mirroring by the time the entry is
        /// removed:
        ///   - if it happened before the second query, that query sees it,
        ///     and this call backs off, leaving the entry and its observers in
        ///     place;
        ///   - if it happened after the second query, it overlaps this call
        ///     and is treated as if it happened after the removal: its
        ///     notification is not mirrored, and the peer has to join again to
        ///     be monitored. For a registry that joined its own locality, the
        ///     local state then reflects the peer's newer lifecycle instead of
        ///     the tombstone, exactly as if the peer had started that
        ///     lifecycle right after this call returned.
        ///
        /// No lock is held while the local supervision state is queried or
        /// while the observers are unregistered on the peer's locality.
        ///
        /// If the latched terminal event is event::failed, i.e. the peer may
        /// have been lost, the observers are unregistered without waiting for
        /// the peer's replies. If the peer doesn't answer any of them (they
        /// fail), its registry name (see registry_name()) is unregistered as
        /// well, fire-and-forget: the lost peer can't remove it anymore, and
        /// later discover_peers() calls must not find its dead registry. A
        /// peer that answers is alive, although this locality fenced it, and
        /// keeps its name, so that other localities can still discover it
        /// (see cleanup_failed_peer()). A live peer whose requests fail
        /// anyway (only its connection to this locality broke) loses its
        /// name, but binds it again with its next heartbeat, if it runs
        /// supervision dispatch (hpx::supervision::init()); a registry name
        /// registered without init() isn't bound again. A peer that
        /// completed
        /// (event::completed) removed its name itself in
        /// hpx::supervision::finalize() and may have registered it again
        /// since, for a new init() cycle, so its name is left alone.
        ///
        /// \param peer_locality The peer locality to remove.
        /// \param generation The peer_snapshot::generation of the entry to
        ///        remove. If \p peer_locality has since been evicted, or left
        ///        and joined again (which creates a new entry, even if its
        ///        join epoch is the same), or its local supervision state is
        ///        no longer terminal, this call is a no-op.
        void evict_fenced(
            hpx::id_type const& peer_locality, std::uint64_t generation);

        /// \cond NOINTERNAL
        struct evict_fenced_action
          : hpx::actions::make_action_t<decltype(&registry::evict_fenced),
                &registry::evict_fenced, evict_fenced_action>
        {
        };
        /// \endcond

    protected:
        // Returns the joined_peer of the existing entry if peer_locality is
        // already fully joined (its target being the peer_locality the join
        // that created the entry was given), having taken a reference to it
        // for the calling join() (see peer_entry::joins). Returns nothing
        // once this call has reserved a fresh entry for it, and the caller is
        // responsible for completing the join.
        std::optional<joined_peer> reserve_ownership(
            hpx::id_type const& peer_locality);

        // `generation` is the peer_entry::generation of the entry the
        // observers are registered for: the lifecycle callback only mirrors
        // notifications while that very entry is still in peers_ (see
        // peer_entry::mirror_sequence).
        std::pair<hpx::id_type, hpx::id_type> register_observers(
            hpx::id_type const& peer_locality, std::uint64_t generation);

        // Evicts a peer that has reached a terminal lifecycle event: erases its
        // entry from peers_, unregisters its lifecycle_observer and
        // activity_observer on peer_locality, and (unless preserve_terminal_
        // state is set) removes peer_locality's local supervision state. Called
        // via hpx::post() from the (lock-free) lifecycle observer callback
        // installed in register_observers(), so that the mtx_ acquisition
        // needed to safely mutate peers_ happens on a separate task rather than
        // inline in that callback (see the comment on register_observers() for
        // why the callback itself must not take mtx_).
        //
        // `generation` identifies which entry to evict: if peer_locality has
        // since been re-joined (a new entry, possibly at the same join_epoch)
        // or already been evicted by a racing terminal notification, this is
        // a no-op. A terminal notification passes the `join_epoch` it was
        // published for, and backs off if the entry moved on to a newer
        // epoch; it waits for the lifecycle notifications being mirrored for
        // the entry to finish before evicting it, since one of them may move
        // it on. leave() passes no `join_epoch`: it releases the reference of
        // its join, whatever epoch the entry is at, and only the last
        // reference removes the entry (see peer_entry::joins).
        //
        // `preserve_terminal_state` is true for terminal-notification-driven
        // evictions (leaving the peer's last published event in place as a
        // tombstone, see cleanup_peer()) and false for an explicit leave().
        void evict_peer(hpx::id_type const& peer_locality,
            std::optional<std::uint64_t> join_epoch, std::uint64_t generation,
            hpx::id_type keep_alive, bool preserve_terminal_state);

        /// Unless \p preserve_terminal_state is set, or another registry on
        /// this locality still uses it, removes a peer's locally tracked
        /// supervision state, and unregisters its observers.
        ///
        /// Performs the actual peer teardown deferred by evict_peer(): first
        /// removes \p peer_locality's locally tracked supervision state, then
        /// unregisters \p lifecycle_observer and \p activity_observer on
        /// \p peer_locality without waiting for the replies. So the part on
        /// this locality is done once this returns, also if the peer is gone.
        /// The state is removed unless \p preserve_terminal_state is true, in
        /// which case that state - which was last set to the peer's terminal
        /// event by register_observers()'s lifecycle callback - is left in
        /// place as a tombstone rather than reset to "unknown". This lets any
        /// admission check still in flight against \p peer_locality (e.g.
        /// check_admission()) keep observing the fenced/terminal outcome after
        /// eviction has run, instead of racing against it. A subsequent join()
        /// re-seeding this locality with a fresh epoch naturally overwrites the
        /// tombstone. Kept separate from evict_peer() because evict_peer() only
        /// posts this work as a task (via hpx::post()) rather than performing
        /// it inline.
        ///
        /// \param peer_locality The locality that owns the observers, and whose
        ///        local supervision state is removed.
        /// \param lifecycle_observer The lifecycle observer id to unregister.
        /// \param activity_observer The activity observer id to unregister.
        /// \param preserve_terminal_state If true, leave peer_locality's
        ///        local supervision state in place instead of removing it.
        static void cleanup_peer(hpx::id_type const& peer_locality,
            hpx::id_type const& lifecycle_observer,
            hpx::id_type const& activity_observer,
            bool preserve_terminal_state);

        /// \brief Undoes what a failed join() did to the state this locality
        ///        keeps for \p peer_locality, before its reservation is
        ///        released.
        ///
        /// \param peer_locality The peer whose join failed.
        /// \param epoch The epoch the join started in that state.
        /// \param fence The join started \p epoch over the tombstone of a
        ///        fenced peer: fence the peer in it, so that the tombstone
        ///        stays.
        /// \param incarnation Transport incarnation observed before the join.
        ///
        /// \note A state the join created is removed by join() itself, once the
        ///       reservation is released.
        static void undo_failed_join(hpx::id_type const& peer_locality,
            std::uint64_t epoch, bool fence,
            std::optional<std::uint64_t> incarnation);

    private:
        /// Unregisters the observers of a peer that evict_fenced() removed
        /// because it was fenced (event::failed), without waiting for the
        /// replies, keeping its local supervision state as a tombstone. Once
        /// the replies arrived, unregisters the peer's registry name if the
        /// peer didn't answer any of them (see unregister_lost_peer_name()).
        ///
        /// \param peer_locality The fenced peer locality.
        /// \param lifecycle_observer The lifecycle observer id to unregister.
        /// \param activity_observer The activity observer id to unregister.
        static void cleanup_failed_peer(hpx::id_type const& peer_locality,
            hpx::id_type const& lifecycle_observer,
            hpx::id_type const& activity_observer);

        /// Unregisters the registry name (see registry_name()) of a peer
        /// that evict_fenced() found lost, fire-and-forget. Never removes the
        /// name of this registry's own locality. A peer that is alive after
        /// all binds its name again with its next heartbeat, if it runs
        /// supervision dispatch (hpx::supervision::init()).
        ///
        /// \param peer_locality The lost peer locality.
        static void unregister_lost_peer_name(
            hpx::id_type const& peer_locality);

        /// Counts a registry entry as a user of the state this locality keeps
        /// for a peer, from its creation until release() or its destruction.
        /// All registries on this locality share that state, so only the last
        /// one that uses it may remove it. One that would have removed it while
        /// others still use it leaves that to the last one.
        class HPX_SUPERVISION_DISPATCH_EXPORT local_state_use
        {
        public:
            explicit local_state_use(hpx::id_type const& peer_locality);
            ~local_state_use();

            local_state_use(local_state_use const&) = delete;
            local_state_use(local_state_use&&) = delete;
            local_state_use& operator=(local_state_use const&) = delete;
            local_state_use& operator=(local_state_use&&) = delete;

            /// Ends the use early, does nothing if that happened already.
            ///
            /// \return Whether this was the last use, and an earlier user has
            ///         left the removal of the state to it.
            bool release() noexcept;

            /// Leaves the removal of the state of \p peer_locality to its last
            /// user, if an entry of any registry on this locality uses it.
            ///
            /// \return Whether the state is still used. The caller has to
            ///         remove it otherwise.
            static bool defer_removal(hpx::id_type const& peer_locality);

        private:
            // The runtime instance (a process may run several of them, one
            // after the other), and the locality id of the peer.
            std::pair<std::size_t, std::uint32_t> key_;
            bool active_ = true;
        };

        /// Internal bookkeeping for a single joined (or joining) peer.
        ///
        /// Not exposed outside the registry; see peer_snapshot for the
        /// plain-data subset safe to hand to external callers.
        struct peer_entry
        {
            explicit peer_entry(hpx::id_type const& peer_locality)
              : peer_locality(peer_locality)
              , state_use(peer_locality)
            {
            }

            /// The locality that owns this peer's. Surfaced read-only via
            /// peer_snapshot::peer_locality.
            hpx::id_type const peer_locality;

            /// Keeps the other registries on this locality from removing the
            /// state of the peer they share with this one.
            local_state_use state_use;

            /// The observer id registered on peer_locality to receive this
            /// peer's terminal lifecycle notification (drives evict_peer()
            /// via hpx::post()).
            hpx::id_type lifecycle_observer;

            /// The observer id registered on peer_locality to receive this
            /// peer's activity notifications (used to keep peer_locality's
            /// local state current between terminal events).
            hpx::id_type activity_observer;

            /// The epoch at which this peer was joined, recorded by join()
            /// and used by evict_peer() (instead of shadow) to identify
            /// and used by evict_peer() to identify which entry a deferred
            /// eviction refers to.
            std::uint64_t join_epoch = 0;

            /// False while a join() call has reserved ownership of this peer's
            /// locality (i.e. is in the process of performing the remote
            /// observer registrations) but has not yet filled in the rest of
            /// the entry. Concurrent join() calls for the same peer wait on
            /// cond_ instead of racing to register duplicate observers.
            bool ready = false;

            /// True once a terminal notification has been observed for this
            /// peer but eviction has not yet completed (deferred via
            /// hpx::post() to evict_peer()). Ensures a terminal notification
            /// racing ahead of join() completion is deferred instead of
            /// dropped, and lets snapshot_peers() exclude a peer that is
            /// already tearing down.
            bool evict_pending = false;

            /// The number of join() calls that returned this entry and haven't
            /// left it yet, guarded by mtx_. Set to 1 when the join that
            /// created the entry completes, incremented for every later join()
            /// that finds it ready (see reserve_ownership()). leave() only
            /// removes the entry once this would drop to zero (see
            /// evict_peer()).
            std::size_t joins = 0;

            /// Unique for each entry this registry creates, surfaced via
            /// peer_snapshot::generation. Lets evict_fenced() tell the entry
            /// it was asked to remove apart from a later one for the same
            /// peer locality.
            std::uint64_t generation = 0;

            /// The number of lifecycle notifications the observer installed
            /// by register_observers() is mirroring onto peer_locality's
            /// local supervision state right now. Incremented before the
            /// callback touches that state and decremented once it is done,
            /// both under mtx_; cond_ is notified when it drops to zero, for
            /// evict_peer().
            std::size_t mirrors_in_flight = 0;

            /// The number of lifecycle notifications mirrored for this entry
            /// so far, incremented under mtx_ once the mirrored state has
            /// been published. evict_fenced() reads it before its terminal
            /// check and only removes the entry if nothing was in flight then,
            /// nothing is in flight at the removal, and the count has not
            /// changed in between, so a newer lifecycle transition cannot slip
            /// in between the check and the removal unnoticed.
            std::uint64_t mirror_sequence = 0;

            /// The preserve_terminal_state argument evict_peer() was called
            /// with when it set evict_pending above, remembered so that
            /// join()'s deferred cleanup_peer() call (once the join in progress
            /// completes) preserves or drops peer_locality's local supervision
            /// state consistently with what the racing terminal notification
            /// requested.
            bool evict_preserve_terminal_state = false;

            /// The join_epoch evict_peer() was called with when it set
            /// evict_pending above. join() only carries out the pending
            /// eviction if the entry is still at this epoch once the
            /// lifecycle notifications being mirrored have finished, so an
            /// eviction for an older epoch cannot remove a peer that came
            /// back meanwhile.
            std::uint64_t evict_pending_epoch = 0;
        };

        mutable hpx::spinlock mtx_;
        hpx::lcos::local::detail::condition_variable cond_;

        std::map<hpx::id_type, peer_entry> peers_;

        // the last peer_entry::generation handed out, guarded by mtx_
        std::uint64_t next_generation_ = 0;
    };
}    // namespace hpx::supervision::server

HPX_REGISTER_ACTION_DECLARATION(hpx::supervision::server::registry::join_action,
    supervision_dispatch_registry_join_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::registry::snapshot_peers_action,
    supervision_dispatch_registry_snapshot_peers_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::registry::leave_action,
    supervision_dispatch_registry_leave_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::registry::evict_fenced_action,
    supervision_dispatch_registry_evict_fenced_action)

#include <hpx/config/warnings_suffix.hpp>
