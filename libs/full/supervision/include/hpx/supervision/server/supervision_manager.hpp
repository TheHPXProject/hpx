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
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/supervision/supervision_api.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#endif

namespace hpx::supervision::server {

    ////////////////////////////////////////////////////////////////////////////
    // Base name used to register the component
    HPX_CXX_EXPORT inline constexpr char const* const supervision_manager_name =
        "supervision_manager/";

    // An observer registered for a target, optionally scoped to a single
    // epoch: if epoch_filter is engaged, only notifications whose epoch
    // matches are delivered to agent, notifications for any other epoch are
    // skipped for this observer.
    struct observer_entry
    {
        hpx::id_type agent;
        std::uint64_t epoch_filter;
    };

    struct waiter_key
    {
        hpx::id_type target;
        std::uint64_t epoch;

        friend bool operator<(waiter_key const& lhs, waiter_key const& rhs)
        {
            if (lhs.target != rhs.target)
                return lhs.target < rhs.target;
            return lhs.epoch < rhs.epoch;
        }

        friend bool operator==(waiter_key const& lhs, waiter_key const& rhs)
        {
            return lhs.target == rhs.target && lhs.epoch == rhs.epoch;
        }
    };

    // A pending await_terminal() waiter together with the point in time after
    // which it is considered abandoned. deadline bounds how long a waiter can
    // stay in waiters_ if it is never reached via the exact-epoch or
    // epoch-supersession drain paths, e.g. because the caller dropped the
    // returned future or the target never publishes another event.
    struct waiter_entry
    {
        hpx::promise<lifecycle_state> promise;
        std::chrono::steady_clock::time_point deadline;
    };

    /// Implements supervision state and lifecycle operations on a locality.
    struct supervision_manager
      : hpx::components::fixed_component_base<supervision_manager>
    {
        using base_type = components::fixed_component_base<supervision_manager>;

        supervision_manager();

        ~supervision_manager();

        void register_server_instance(char const* service_name,
            std::uint32_t locality_id, error_code& ec = throws);
        void unregister_server_instance(error_code& ec = throws) const;

        // Supervision API implementation

        /// \brief Applies epoch/terminal-latch state-mutation rules,
        ///        resolves any await_terminal() waiters affected by the
        ///        transition, and invokes registered per-target lifecycle
        ///        observers and activity observers for this call.
        ///
        /// \param target Target whose supervision state is updated. Must
        ///               live on this locality.
        /// \param ev Lifecycle event to apply.
        /// \param epoch Epoch associated with \p ev.
        ///
        /// \returns The result of applying \p ev to target's state.
        publish_result publish_event(
            hpx::id_type const& target, event ev, std::uint64_t epoch);

        /// \cond NOINTERNAL
        struct publish_event_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::publish_event),
                &supervision_manager::publish_event, publish_event_action>
        {
        };
        /// \endcond

        /// \cond NOINTERNAL
        /// \brief Records an event like publish_event(), but returns as
        ///        soon as it is recorded, without waiting for the observers.
        ///
        /// The state of \p target is written before this returns, and the
        /// completion of the await_terminal() waiters the event resolves is
        /// scheduled (they may not have woken up yet). The observers are
        /// notified in the background: those on one locality one after the
        /// other, different localities independently of each other. On each
        /// locality, the event is delivered after the events of \p target
        /// published earlier with this function or with publish_heartbeat()
        /// (in the order they were recorded), and after the notification of
        /// the current state register_observer() sent. It is not ordered
        /// against events published with publish_event(), whose delivery
        /// waits for a heartbeat only (a callback handling one of those may
        /// publish this one): a terminal event published with
        /// publish_event() may overtake it. An observer never gets a
        /// non-terminal event of an epoch after the terminal event of that
        /// epoch, though, such an event is dropped for it (see
        /// agent::invoke_if_active()). A failed delivery is logged, for each
        /// observer.
        ///
        /// Backs the asynchronous hpx::supervision::publish_event(), whose
        /// future becomes ready once the event was recorded.
        ///
        /// \param target Target whose supervision state is updated. Must
        ///               live on this locality.
        /// \param ev Lifecycle event to apply.
        /// \param epoch Epoch associated with \p ev.
        ///
        /// \returns The result of applying \p ev to target's state.
        publish_result publish_event_in_background(
            hpx::id_type const& target, event ev, std::uint64_t epoch);

        struct publish_event_in_background_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::publish_event_in_background),
                &supervision_manager::publish_event_in_background,
                publish_event_in_background_action>
        {
        };

        /// The result of publish_event_tracked().
        struct tracked_publication
        {
            publish_result result = publish_result::applied;

            /// Ready once every observer got the event or its delivery
            /// failed. Not valid if the event wasn't applied.
            hpx::shared_future<void> delivered;
        };

        /// \brief Does the same as publish_event_in_background(), and lets
        ///        the caller wait for the deliveries as long as it likes.
        ///
        /// Not exposed as an action: only meant for code on the locality of
        /// \p target, e.g. a locality that leaves and waits a limited time for
        /// its observers to learn about it (see
        /// hpx::supervision::supervision_manager::publish_event_tracked()).
        tracked_publication publish_event_tracked(
            hpx::id_type const& target, event ev, std::uint64_t epoch);
        /// \endcond

        /// \cond NOINTERNAL
        /// \brief Publishes a non-terminal event as a sign of life of
        ///        \p target. Does the same as publish_event(), but doesn't
        ///        wait for the observers.
        ///
        /// The observers on a locality that hasn't replied to all earlier
        /// events of \p target yet are skipped: a locality that crashed may
        /// not reply until failure detection has fenced it, and must delay
        /// neither the heartbeats for the other localities nor the next
        /// heartbeat. They get a later one, so \p ev must be published again
        /// and again. Not a heartbeat that changes the state of \p target
        /// (e.g. running after a suspicion), though: it is delivered to
        /// every observer, in order, like an event published with
        /// publish_event_in_background(). Events published later are still
        /// delivered after this
        /// one, and publish_event() waits for that: as for the notification
        /// of the current state (see register_observer()), a callback
        /// handling a heartbeat must not publish an event for \p target with
        /// publish_event() (use
        /// publish_event_no_notify()). Not exposed as an action, like
        /// publish_event_no_notify().
        ///
        /// If this is the first event of \p target, the activity observers
        /// are notified asynchronously. Later activity notifications for
        /// \p target are delivered after that, so they may be asynchronous
        /// as well, e.g. the one remove_target() causes.
        ///
        /// \param target Target whose supervision state is updated. Must
        ///               live on this locality.
        /// \param ev Lifecycle event to apply, must not be terminal.
        /// \param epoch Epoch associated with \p ev.
        ///
        /// \returns The result of applying \p ev to target's state.
        publish_result publish_heartbeat(
            hpx::id_type const& target, event ev, std::uint64_t epoch);
        /// \endcond

        /// \cond NOINTERNAL
        /// \brief Applies the same epoch/terminal-latch state-mutation
        ///        rules as publish_event() and resolves any
        ///        await_terminal() waiters affected by the transition, but
        ///        never invokes registered per-target lifecycle observers
        ///        or activity observers for this call.
        ///
        /// Meant purely as a state write for consumers of
        /// query_state()/check_admission()/await_terminal(), not as a
        /// notification mechanism - in particular, calling this from
        /// within a lifecycle observer callback registered for \p target
        /// cannot re-invoke that observer, unlike publish_event(). Not
        /// exposed as an action: like check_admission(), this is only ever
        /// meant to be called on the locality \p target lives on.
        ///
        /// \param target Target whose supervision state is updated. Must
        ///               live on this locality.
        /// \param ev Lifecycle event to apply.
        /// \param epoch Epoch associated with \p ev.
        ///
        /// \returns The result of applying \p ev to target's state.
        publish_result publish_event_no_notify(
            hpx::id_type const& target, event ev, std::uint64_t epoch);
        /// \endcond

        lifecycle_state query_state(hpx::id_type const& target);

        /// \cond NOINTERNAL
        struct query_state_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::query_state),
                &supervision_manager::query_state, query_state_action>
        {
        };
        /// \endcond

        /// \brief Registers agent as an observer of target.
        ///
        /// Returns right away, without waiting for any notification this
        /// sends: the notification of target's current state (if it has one)
        /// and the activity_transition::first_observer notification (if this
        /// is target's first observer) are delivered asynchronously. agent
        /// gets the notification of the current state before any event
        /// published later, and the activity observers get the
        /// first_observer notification after agent got the notification of
        /// the current state and before any later activity notification for
        /// target. Waiting for the deliveries here would make the caller (for
        /// a remote agent, a thread of this locality) wait for an agent whose
        /// locality may have died, which can keep this locality from
        /// stopping.
        ///
        /// An activity notification reserved while the first_observer one is
        /// on its way is delivered after it, without waiting for it (see
        /// reserve_activity_notification_locked()), so the callbacks may
        /// call remove_target() or unregister_observer() for target. An
        /// event published while the notification of the current state to
        /// agent is on its way is delivered to agent after it, and
        /// publish_event() waits for that: the callback for the current state
        /// must not publish an event for target with publish_event() (use
        /// publish_event_no_notify()). If agent's locality is lost before it
        /// replied to that notification, agent is dropped instead, and gets
        /// no later event (see wait_for_initial_notification()).
        ///
        /// Throws hpx::error::service_unavailable once refuse_new_observers()
        /// was called (the locality is leaving).
        hpx::id_type register_observer(hpx::id_type const& target,
            hpx::id_type const& agent,
            std::uint64_t epoch_filter = static_cast<std::uint64_t>(-1));

        /// \cond NOINTERNAL
        struct register_observer_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::register_observer),
                &supervision_manager::register_observer,
                register_observer_action>
        {
        };
        /// \endcond

        void unregister_observer(hpx::id_type const& observer_handle);

        /// \cond NOINTERNAL
        struct unregister_observer_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::unregister_observer),
                &supervision_manager::unregister_observer,
                unregister_observer_action>
        {
        };
        /// \endcond

        /// \brief Clears all locally tracked state for `target`.
        ///
        /// Unlike unregister_observer(), which removes a single previously
        /// registered observer handle (and leaves any recorded lifecycle state
        /// for its target(s) intact), remove_target() unconditionally forgets
        /// every piece of local bookkeeping this supervision manager holds for
        /// `target` - its recorded lifecycle state and current epoch (see
        /// publish_event()), and any per-target observers still registered for
        /// it (see register_observer()) - regardless of any specific observer
        /// handle. Intended for callers that know `target` will never be
        /// queried or observed again locally (e.g. after a failed registration
        /// that seeded some state for it, or once a peer has been evicted) and
        /// want to reclaim that local state instead of letting it accumulate
        /// indefinitely.
        void remove_target(hpx::id_type const& target);

        /// \cond NOINTERNAL
        struct remove_target_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::remove_target),
                &supervision_manager::remove_target, remove_target_action>
        {
        };
        /// \endcond

        /// \brief Unconditionally clears all locally tracked state.
        ///
        /// Snapshots every target currently present in states_ or observers_
        /// under mtx_, releases the lock, then calls remove_target() for each
        /// one in turn, reusing its existing per-target teardown (waiter
        /// invalidation, activity-observer notifications, agent/state cleanup)
        /// instead of duplicating that logic here. Targets added concurrently
        /// with (or after) the snapshot are left untouched. If states_ and
        /// observers_ are empty at snapshot time, this is a no-op: tidy() never
        /// reports an error and never fires any notification of its own for the
        /// "nothing to do" case. Local-only: unlike remove_target(), this is
        /// not exposed as a remote action.
        ///
        /// \note This is meant for teardown of this locality's supervision
        ///       state at shutdown. After tidy() has been called, remote
        ///       activity agents are no longer waited for or notified. It
        ///       returns once all activity notifications were delivered,
        ///       including those delivered asynchronously (see
        ///       register_observer()), so it must not be called from an
        ///       observer callback.
        void tidy();

        /// \brief Invalidates every pending await_terminal() waiter.
        ///
        /// Drains all of waiters_, regardless of target or epoch, and sets
        /// each drained promise to an hpx::error::invalid_status exception.
        /// Unlike tidy(), this also reaches waiters registered for targets
        /// this manager has no recorded state for (e.g. a peer locality
        /// polled by a failure detector). Any await_terminal() call made
        /// afterwards that would have to register a new waiter fails right
        /// away with the same error. Run as a pre-shutdown function, so the
        /// continuations attached to the drained futures still execute
        /// while the runtime is active, instead of from this object's
        /// destructor once it has stopped. Local-only, not exposed as a
        /// remote action. Meant for runtime shutdown only, applications must
        /// not call it.
        void cancel_all_waiters();

        /// \brief Records that this locality has started to shut down.
        ///
        /// Called by the runtime as soon as this locality learns that the
        /// application is shutting down: on the root locality when
        /// hpx::finalize() starts shutting down all localities, on every
        /// other locality when the first termination detection token
        /// arrives, and on any locality when it stops (e.g. when it
        /// disconnects). This is before any pre-shutdown function runs, see
        /// is_shutting_down(). Idempotent, local-only, not exposed as a
        /// remote action. Meant for the runtime only, applications must not
        /// call it.
        ///
        /// \param removed Whether this locality has been removed by another
        ///                one (hpx::force_disconnect()), see was_removed().
        ///                Once recorded, a later call doesn't clear it.
        void start_shutdown(bool removed = false) noexcept;

        /// \brief Returns whether start_shutdown() has been called.
        ///
        /// Long-running supervision services, such as the periodic loops of
        /// the supervision dispatcher, check this to end on their own once
        /// the runtime shuts down. The runtime's termination detection (and
        /// a locality stopping) waits until no HPX thread is left, so a loop
        /// that keeps running on a locality whose application never
        /// finalized supervision would otherwise keep the whole application
        /// from shutting down.
        [[nodiscard]] bool is_shutting_down() const noexcept;

        /// \brief Returns whether this locality shuts down because another
        ///        one removed it with hpx::force_disconnect(), see
        ///        start_shutdown().
        ///
        /// A removed locality can't reach the others anymore: services that
        /// shut down with the runtime skip the remote calls they would make
        /// otherwise (they would wait for answers that never come), e.g. the
        /// supervision dispatcher doesn't unregister its registry name, which
        /// is kept on locality 0.
        [[nodiscard]] bool was_removed() const noexcept;

        /// \brief Refuses (or accepts again) new per-target and activity
        ///        observers.
        ///
        /// Once refused, register_observer() and register_activity_observer()
        /// throw hpx::error::service_unavailable. Called when this locality
        /// starts leaving (hpx::supervision::finalize()), so that no locality
        /// starts waiting for it, and it starts no new deliveries (which may
        /// have to wait for the new observer), while it leaves. Observers
        /// registered before are still notified. Local-only, not exposed as a
        /// remote action.
        void refuse_new_observers(bool refuse) noexcept;

        /// \brief Registers a locality-scoped activity observer.
        ///
        /// Replays targets that are already active when registration takes its
        /// snapshot.
        ///
        /// The snapshot of the target's tracked state and the insertion of the
        /// observer into the tracked set happen atomically under `mtx_`, which
        /// guarantees the observer receives exactly one notification for the
        /// target's current state: either the replay (if already active at
        /// registration time) or a live transition that raced with
        /// registration, but never both and never neither.
        ///
        /// Delivery of that notification (replay or live) happens after `mtx_`
        /// is released and is therefore not ordered relative to any other
        /// concurrent live notification for the same target; callers must not
        /// assume replay is delivered before or after a racing live event.
        ///
        /// Throws hpx::error::service_unavailable once refuse_new_observers()
        /// was called (the locality is leaving).
        hpx::id_type register_activity_observer(hpx::id_type const& agent,
            std::uint64_t epoch_filter = static_cast<std::uint64_t>(-1));

        /// \cond NOINTERNAL
        struct register_activity_observer_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::register_activity_observer),
                &supervision_manager::register_activity_observer,
                register_activity_observer_action>
        {
        };
        /// \endcond

        /// \brief Unregisters an activity observer.
        ///
        /// The handle must have been returned by register_activity_observer().
        /// As with unregister_observer(), no orphaned callbacks fire after this
        /// call completes. `observer_handle` must have been returned by
        /// register_activity_observer(); a handle returned by
        /// register_observer() instead (i.e. found in agents_ rather than
        /// activity_observers_) is rejected.
        void unregister_activity_observer(hpx::id_type const& observer_handle);

        /// \cond NOINTERNAL
        struct unregister_activity_observer_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::unregister_activity_observer),
                &supervision_manager::unregister_activity_observer,
                unregister_activity_observer_action>
        {
        };
        /// \endcond

        // Resolve once `target` reaches a terminal event (`completed` or
        // `failed`) within `epoch`. If `target` has already reached a terminal
        // event within `epoch` at the time of the call, the returned future is
        // ready immediately. Otherwise, the returned future becomes ready when
        // `publish_event` next records a terminal event for `target` under the
        // exact same epoch. Waiters registered for an epoch that is superseded
        // by a higher epoch (see the epoch semantics of `publish_event`) never
        // reach a terminal event under that epoch; instead, their future
        // becomes exceptional with an `hpx::error::stale_state` exception
        // describing the epoch that superseded them. A waiter that is reached
        // by neither of these two paths (e.g. the caller drops the returned
        // future, or `target` never publishes another event) is bounded by a
        // deadline set from `timeout` (relative to registration time), or a
        // built-in default if `timeout` is left at its sentinel value
        // `std::chrono::steady_clock::duration::max()`: it is swept and its
        // future made exceptional with an `hpx::error::future_cancelled`
        // exception at or after that deadline passes, so entries in waiters_
        // cannot accumulate indefinitely. This is enforced by sweep_timer_
        // independently of any further activity for `target`, in addition to
        // the opportunistic sweep performed by this function and
        // publish_event() as a fast path. Once cancel_all_waiters() has run
        // (as a pre-shutdown step), every pending waiter's future has been
        // made exceptional with an `hpx::error::invalid_status` exception, and
        // a call that would have to register a new waiter returns such a
        // future right away.
        hpx::future<lifecycle_state> await_terminal(hpx::id_type const& target,
            std::uint64_t epoch = 0,
            std::chrono::steady_clock::duration timeout =
                (std::chrono::steady_clock::duration::max) ());

        /// \cond NOINTERNAL
        struct await_terminal_action
          : hpx::actions::make_action_t<
                decltype(&supervision_manager::await_terminal),
                &supervision_manager::await_terminal, await_terminal_action>
        {
        };
        /// \endcond

        // Pure local read of the terminal latch state maintained for
        // `target`; see hpx::supervision::check_admission() for the exact
        // semantics. Not exposed as an action: unlike publish_event()/
        // query_state(), this is only ever meant to be called on the
        // locality `target` lives on.
        dispatch_outcome check_admission(
            hpx::id_type const& target, std::uint64_t epoch = 0) const noexcept;

    protected:
        // How the observers of a target are notified of an event.
        enum class delivery_mode : std::uint8_t
        {
            none,         // see publish_event_no_notify()
            wait,         // see publish_event()
            heartbeat,    // see publish_heartbeat()
            background    // see publish_event_in_background()
        };

        // Shared implementation of publish_event(), publish_heartbeat(),
        // publish_event_in_background(), and publish_event_tracked().
        // tracked_publication::delivered is valid only for
        // delivery_mode::background.
        tracked_publication publish_and_notify(hpx::id_type const& target,
            event ev, std::uint64_t epoch, delivery_mode mode);

        // Whether an event of target published in the background is still
        // being delivered to some locality (see
        // outstanding_delivery::background).
        bool background_delivery_pending(hpx::id_type const& target) const;

        // Sends `notification` to all observers of `target`, and returns one
        // future for each locality that has some of them. The observers on
        // the same locality are notified one after the other, different
        // localities at the same time. An observer gets the notification
        // after that of the current state register_observer() sent it
        // (unless its locality is lost meanwhile, see
        // wait_for_initial_notification()), and after an outstanding
        // heartbeat for its locality. If `notification`
        // is a heartbeat itself, all observers on a locality are skipped
        // instead if one of them would have to wait, or if any other event of
        // `target` is outstanding there. An event published in the background
        // (delivery_mode::background) is delivered on each locality after the
        // one published in the background before it as well.
        std::vector<hpx::future<void>> fire_events(hpx::id_type const& target,
            lifecycle_event_notification const& notification,
            delivery_mode mode);

        // Updates outstanding_deliveries_ once the observers of `target` on
        // `locality` were notified of an event: of the heartbeat with the
        // given id, or of any other event (0).
        void finish_delivery(hpx::id_type const& target, std::uint32_t locality,
            std::uint64_t heartbeat_id);

        // Delivers `notification` to the single per-target observer `agent`,
        // if it is still registered. If sending to a remote observer fails
        // with locality_was_disconnected, or its locality was disconnected,
        // the observer is unregistered and the returned future does not
        // become exceptional. Any other failure (e.g. the callback threw,
        // whatever the error) does, and the caller logs it. A failed delivery
        // never changes the state of `target`: the event was published on
        // this locality, only its redistribution to the observer failed.
        hpx::future<void> fire_event(hpx::id_type const& target,
            hpx::id_type const& agent,
            lifecycle_event_notification notification);

        // The delivery of the notification of the current state of a target
        // that register_observer() sent to an observer, see
        // pending_initial_notifications_.
        struct initial_delivery_state
        {
            // set by complete(), so that the promise is set once only
            std::atomic<bool> completed{false};
            hpx::promise<void> promise;

            // made ready by complete()
            hpx::shared_future<void> delivered = promise.get_future().share();

            // Set by the first event that waits for the notification: it
            // starts the probing of the observer's locality, once for all of
            // them (see wait_for_initial_notification()).
            std::atomic<bool> probing{false};

            // The probes not answered yet, used only by the task that probes
            // (see probe_until_delivered()). They are kept here, not in the
            // task: a task that fails leaves them outstanding, and the next
            // one must count them.
            std::vector<hpx::future<lifecycle_state>> probes;

            // Makes delivered ready. Called once the observer replied, or
            // once it was dropped because its locality is lost, whichever
            // comes first.
            void complete();
        };

        // Unregisters the per-target observer agent of target, whose locality
        // is lost, and delivers the last_observer_unregistered notification
        // if it was target's last observer. Does nothing if agent isn't
        // registered for target (anymore). If given, notification is
        // completed once agent is unregistered, before the activity
        // notification is delivered: an activity observer that doesn't return
        // must not keep the events waiting for notification.
        void drop_lost_observer(hpx::id_type const& target,
            hpx::id_type const& agent,
            std::shared_ptr<initial_delivery_state> const& notification =
                nullptr);

        // Returns a future that becomes ready once the notification of the
        // current state to agent was delivered (and the events after it may
        // be delivered), or once agent was dropped because its locality is
        // lost. Nothing else would complete the notification if that locality
        // died after it got the notification, but before it replied: no send
        // fails then. While the notification is on its way to a remote
        // agent, its locality is therefore probed every
        // initial_notification_probe_interval, by one task for all events
        // that wait for it, and agent is dropped once a probe can't be sent
        // there, or the locality was disconnected. At most
        // max_unanswered_probes are outstanding: if all of them were sent
        // before the locality died and are never answered, only the
        // disconnection of the locality ends the wait. The probing starts
        // only once an event is ready to go to that locality: an earlier
        // heartbeat to it that is never answered is ended only by failure
        // detection or force_disconnect.
        hpx::future<void> wait_for_initial_notification(
            hpx::id_type const& target, hpx::id_type const& agent,
            std::shared_ptr<initial_delivery_state> notification);

        // The probing of wait_for_initial_notification(): probes the
        // locality of agent until notification is completed, and drops agent
        // if the locality is lost.
        void probe_until_delivered(hpx::id_type const& target,
            hpx::id_type const& agent, std::uint32_t agent_locality,
            std::shared_ptr<initial_delivery_state> const& notification);

        // Completes the notification of the current state of target sent to
        // agent, and removes it from pending_initial_notifications_.
        void complete_initial_notification(hpx::id_type const& target,
            hpx::id_type const& agent,
            std::shared_ptr<initial_delivery_state> const& notification);

        // Delivers `notification` to each entry in `observers` (a snapshot of
        // activity_observers_ taken by the caller), skipping any observer whose
        // epoch_filter does not match. Local delivery is synchronous: each
        // observer's callback has already run by the time the returned future
        // becomes ready. One observer's failure does not prevent delivery to
        // the remaining observers. Used by publish_event()/
        // register_observer()/unregister_observer()/fire_event() so that the
        // activity_observers_ snapshot determining delivery of a
        // first_event/first_observer/last_observer_unregistered transition is
        // taken in the very same mtx_ critical section as the
        // states_/observers_ mutation that drives the transition, instead of in
        // a later, separate critical section: otherwise, a
        // register_activity_observer() call that acquires mtx_ in between would
        // install its agent into activity_observers_ in time to receive this
        // transition's live notification *and* see the already-mutated state in
        // its own replay snapshot, delivering the same transition to that agent
        // twice (or, symmetrically, delivering it zero times).
        hpx::future<void> deliver_activity_notification(
            activity_notification const& notification,
            std::vector<observer_entry> const& observers);

        // The next activity notification for a target, see
        // reserve_activity_notification_locked().
        struct activity_slot
        {
            // tells this notification apart from a later one for the target
            std::uint64_t id = 0;

            // made ready once this notification was delivered
            hpx::promise<void> delivered;

            // the future of delivered
            hpx::shared_future<void> delivered_future;

            // the notification for the target that has to be delivered
            // before this one, if it wasn't delivered yet
            hpx::shared_future<void> predecessor;

            // whether this notification is delivered by a thread of its own,
            // without the caller waiting for it, see
            // reserve_activity_notification_locked()
            bool asynchronous = false;
        };

        // Reserves the next activity notification for target, so that it is
        // not delivered before an earlier notification for target that is
        // delivered asynchronously. Has to be called with mtx_ held, in the
        // critical section that decides on the transition.
        //
        // A notification is delivered asynchronously if asynchronous is set
        // (see register_observer()), or if an earlier asynchronous one for
        // target wasn't delivered yet. The caller must not wait for it then:
        // the earlier one may wait for the caller to return (for instance
        // remove_target() called by an activity observer for its
        // first_observer notification, or fire_event() when the lifecycle
        // observer whose initial notification the first_observer one waits
        // for asks to be unregistered), which would never end. Any other
        // notification is delivered synchronously by the caller, right away.
        // Those are not ordered among themselves, as one may be reserved from
        // within the callbacks invoked for another one as well (for instance
        // remove_target() from a lifecycle observer invoked by
        // publish_event()).
        activity_slot reserve_activity_notification_locked(
            std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
            bool asynchronous = false);

        // Delivers notification for the target of slot to observers (see
        // deliver_activity_notification()). A synchronous slot (see
        // reserve_activity_notification_locked()) is delivered right away by
        // the calling thread, which returns once it was delivered, just like
        // deliver_activity_notification() does. An asynchronous one is
        // delivered by a thread of its own once the notification before it
        // and, if valid, after were delivered, and this returns right away.
        // Once tidy() has started, after is no longer waited for: it is the
        // delivery of an initial notification to a lifecycle observer, which
        // may be remote and never answer.
        void deliver_activity_notification_in_order(activity_slot slot,
            activity_notification const& notification,
            std::vector<observer_entry> observers,
            hpx::shared_future<void> after = {});

        // Delivers `notification` to the single activity observer identified by
        // `agent`, if it is still registered. Removes `agent` from
        // activity_observers_ if its callback signals it no longer wants to be
        // invoked.
        hpx::future<void> fire_activity_event(
            hpx::id_type const& agent, activity_notification notification);

        // Returns true if this removed the last remaining per-target observer
        // for `target` (i.e. its per-target observer count just transitioned
        // from one to zero), so the caller can fire an
        // activity_transition::last_observer_unregistered notification once
        // mtx_ has been released.
        bool unregister_observer_target(
            hpx::id_type const& target, hpx::id_type const& observer_handle);

        // Returns the epoch currently recorded for `target`, or 0 if no epoch
        // has been recorded yet. Used to populate the `epoch` field of activity
        // notifications that are not themselves triggered by a publish_event()
        // call (i.e. first_observer/ last_observer_unregistered).
        std::uint64_t current_epoch_for(hpx::id_type const& target) const;

        using waiters_t = std::vector<waiter_entry>;
        using stale_waiters_t =
            std::vector<std::pair<std::uint64_t, waiters_t>>;

        // Result of apply_event_and_resolve(): shared by publish_event() and
        // publish_event_no_notify(), which differ only in whether they go on
        // to deliver `notification`/the first_event activity transition to
        // observers_/activity_observers_ once result == applied.
        struct apply_event_outcome
        {
            publish_result result;
            lifecycle_event_notification notification;
            bool had_state_before = false;
            std::vector<observer_entry> activity_observers_snapshot;

            // The state the event replaced (unknown and 0 if had_state_before
            // is false), read in the same critical section as the event was
            // recorded in: tells publish_and_notify() whether the event
            // changed the state, and whether it opened a new epoch.
            event previous_event = event::unknown;
            std::uint64_t previous_epoch = 0;

            // reserved for the activity_transition::first_event notification,
            // if it has to be delivered (see activity_slot)
            std::optional<activity_slot> slot;
        };

        // Shared implementation of publish_event()/publish_event_no_notify():
        // performs the epoch/terminal-latch state mutation and resolves any
        // await_terminal() waiters affected by it (on a new thread, as their
        // continuations may block), but stops short of delivering anything to
        // observers_/activity_observers_, which is left to the caller.
        // mode tells how the caller delivers the notifications.
        apply_event_outcome apply_event_and_resolve(hpx::id_type const& target,
            event ev, std::uint64_t epoch, delivery_mode mode);

        // A waiter that was swept because its deadline passed, together with
        // the (target, epoch) it was registered for; unlike stale_waiters_t,
        // expired waiters are not scoped to a single target since the expiry
        // sweep walks the entire waiters_ map.
        struct expired_waiter
        {
            hpx::id_type target;
            std::uint64_t epoch;
            hpx::promise<lifecycle_state> promise;
        };
        using expired_waiters_t = std::vector<expired_waiter>;

        // Helpers used to implement publish_event(); see the .cpp file for
        // details on the locking discipline each of these follows.
        struct apply_result
        {
            lifecycle_event_notification notification;
            waiters_t to_resolve;
        };

        waiters_t drain_terminal_waiters_locked(
            std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
            std::uint64_t epoch, event last_event);

        stale_waiters_t drain_stale_waiters_locked(
            std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
            std::uint64_t epoch);

        apply_result apply_new_epoch_locked(std::unique_lock<hpx::spinlock>& l,
            hpx::id_type const& target, supervision::event ev,
            std::uint64_t epoch);

        std::optional<apply_result> apply_current_epoch_locked(
            std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target,
            supervision::event ev, std::uint64_t epoch);

        static void invalidate_stale_waiters(hpx::id_type const& target,
            std::uint64_t epoch, stale_waiters_t& stale);

        static void resolve_terminal_waiters(
            lifecycle_event_notification const& notification,
            waiters_t& to_resolve);

        // Walks the entire waiters_ map and drains any waiter whose deadline is
        // at or before `now`, regardless of target/epoch. Also recomputes
        // earliest_deadline_ as a byproduct of this scan, folding over the
        // deadlines of the waiters that survive. The caller invalidates the
        // returned waiters after the lock has been released.
        expired_waiters_t drain_expired_waiters_locked(
            std::unique_lock<hpx::spinlock>& l,
            std::chrono::steady_clock::time_point now);

        // Completes each waiter swept by drain_expired_waiters_locked() with
        // future_cancelled, on a thread of its own. on_completed, if given,
        // is called on that thread once the waiter's promise is set.
        static void invalidate_expired_waiters(expired_waiters_t& expired,
            hpx::function<void()> const& on_completed = {});

        // Ends a piece of work counted in callbacks_in_flight_: wakes the
        // destructor or cancel_all_waiters() once none is left.
        void callback_finished();

        // Drains *all* waiters registered for `target`, across every epoch
        // (unlike drain_stale_waiters_locked, which only drains epochs below a
        // cutoff). Used when the target is being removed entirely, so no waiter
        // should be left behind regardless of which epoch it was registered
        // under.
        stale_waiters_t drain_all_waiters_for_target_locked(
            std::unique_lock<hpx::spinlock>& l, hpx::id_type const& target);

        // Opportunistic, lazy cleanup for abandoned await_terminal() waiters:
        // acquires mtx_, drains any waiter past its deadline, then invalidates
        // the drained waiters after releasing the lock. Called from both
        // await_terminal() and publish_event() so that abandoned waiters are
        // bounded without a dedicated background sweep thread. Skips the
        // full-map scan in drain_expired_waiters_locked() entirely whenever
        // earliest_deadline_ indicates no waiter could possibly have expired
        // yet.
        void sweep_expired_waiters();

        // Arms (or re-arms) sweep_timer_ so it fires at or after
        // earliest_deadline_, unless it is already armed for a deadline at or
        // before that; this is the guaranteed backstop that lets
        // sweep_expired_waiters() reach waiters registered for a target whose
        // locality never sees another await_terminal()/publish_event() call. A
        // no-op if waiters_ is currently empty. Called with mtx_ held (both
        // after a new (possibly earlier) deadline is registered in
        // await_terminal() and from sweep_timer_callback() itself, to re-arm
        // for the next earliest deadline once the timer fires) and returns
        // with mtx_ held again, but internally releases mtx_ (via
        // sweep_timer_mtx_ instead) around the actual pool_timer calls; see
        // the .cpp file for why.
        void arm_sweep_timer_locked(std::unique_lock<hpx::spinlock>&& l);

        // Callback invoked by sweep_timer_ when it fires: drains and
        // invalidates any waiters past their deadline, then re-arms the timer
        // (via arm_sweep_timer_locked()) for whatever deadline is earliest
        // among the waiters that remain. sweep_timer_ is one-shot, so re-arming
        // here is what turns it into a recurring backstop.
        bool sweep_timer_callback();

        // Recomputes earliest_deadline_ from scratch by folding over every
        // remaining waiter in waiters_. Called by
        // drain_terminal_waiters_locked() and drain_stale_waiters_locked(),
        // which only touch a single target/epoch bucket (or a small range of
        // buckets) and therefore cannot otherwise tell whether the waiter(s)
        // they just erased held the current earliest deadline.
        // drain_expired_waiters_locked() does not use this helper: since it
        // already performs a full scan of waiters_, it derives the new earliest
        // deadline directly as a byproduct of that scan instead.
        void recompute_earliest_deadline_locked(
            std::unique_lock<hpx::spinlock>& l);

        // Removes the target from the agent's entry in agents_ (the agent ->
        // targets inverse map) and erases the entry entirely once it becomes
        // empty.
        void remove_target_from_agents_locked(
            std::unique_lock<hpx::spinlock>& l, hpx::id_type const& agent,
            hpx::id_type const& target);

    private:
        mutable hpx::spinlock mtx_;

        // Serializes the actual pool_timer::init()/stop()/start() calls made by
        // arm_sweep_timer_locked() and by the destructor, which perform them
        // with mtx_ released (see arm_sweep_timer_locked() for why):
        // sweep_timer_ is not safe against concurrent init()/stop()/start()
        // calls, so this dedicated (non-busy-wait) lock protects it instead of
        // mtx_.
        hpx::spinlock sweep_timer_mtx_;

        mutable std::string instance_name_;

        // Set once tidy() starts (it is only used for shutdown teardown);
        // see fire_activity_event().
        std::atomic<bool> tearing_down_{false};

        // Made ready once tidy() starts, see
        // deliver_activity_notification_in_order().
        hpx::promise<void> teardown_started_promise_;
        hpx::shared_future<void> teardown_started_ =
            teardown_started_promise_.get_future().share();

        // registered events: targets -> states
        std::map<hpx::id_type, lifecycle_state> states_;
        // registered observers: targets -> observer entries (agent +
        // optional epoch filter)
        std::map<hpx::id_type, std::vector<observer_entry>> observers_;
        // inverse lookup for agents: agents -> targets
        std::map<hpx::id_type, std::vector<hpx::id_type>> agents_;

        // registered activity observers (see register_activity_observer()):
        // locality-scoped, not keyed by target, so every entry here is
        // delivered every activation/ deactivation transition recorded for any
        // target this manager tracks (filtered only by each entry's own
        // epoch_filter). Kept entirely separate from observers_/agents_ above
        // so that this collection only ever holds handles returned by
        // register_activity_observer(), never ones returned by
        // register_observer().
        std::vector<observer_entry> activity_observers_;

        // Records, for every target currently tracked (i.e. present in states_
        // or observers_, see register_activity_observer()), the time it
        // originally transitioned to activity_state::active. Populated the
        // first time a target's tracked state flips from false to true (in
        // publish_event()/register_observer(), guarded by try_emplace() so a
        // later trigger never overwrites the original activation time), and
        // erased once a target is no longer tracked by either signal (in
        // unregister_observer_target()'s callers). Consulted by
        // register_activity_observer() to populate the event_time of an
        // activity_transition::already_active replay with the target's original
        // activation time rather than the time of registration, per
        // activity_notification::event_time.
        std::map<hpx::id_type, std::chrono::steady_clock::time_point>
            activated_at_;

        // A notification that was sent without waiting for it to be
        // delivered (see publish_heartbeat() and
        // reserve_activity_notification_locked()). id tells an entry apart
        // from a later one for the same key.
        struct pending_delivery
        {
            std::uint64_t id = 0;
            hpx::shared_future<void> delivered;
        };

        // Notifications of the current state of a target sent by
        // register_observer() and not delivered yet, by (target, agent).
        // fire_events() delivers an event to agent only after it, see
        // wait_for_initial_notification(). An entry is removed once its
        // notification was completed, see initial_delivery_state::complete().
        std::map<std::pair<hpx::id_type, hpx::id_type>,
            std::shared_ptr<initial_delivery_state>>
            pending_initial_notifications_;

        // The events of a target that were sent to the observers on one
        // locality, but not delivered to all of them yet.
        struct outstanding_delivery
        {
            // the heartbeat, if any (its id is 0 otherwise)
            pending_delivery heartbeat;

            // Ready once the last event published with
            // publish_event_in_background() (or publish_event_tracked()) was
            // delivered to the observers on the locality. The next one is
            // delivered after it. May be ready already, or not valid.
            hpx::shared_future<void> background;

            // the number of other events, see publish_event()
            std::size_t events = 0;
        };

        // By (target, locality of the observers). An entry exists only while
        // something is outstanding, see fire_events() and finish_delivery().
        std::map<std::pair<hpx::id_type, std::uint32_t>, outstanding_delivery>
            outstanding_deliveries_;

        // The last asynchronously delivered activity notification reserved
        // for a target and not delivered yet, see
        // reserve_activity_notification_locked().
        std::map<hpx::id_type, pending_delivery>
            pending_activity_notifications_;

        // source of the pending_delivery::id and activity_slot::id values
        std::uint64_t next_delivery_id_ = 0;

        // Held by every publication that notifies observers from before it
        // records an event until fire_events() registered its deliveries in
        // outstanding_deliveries_ (it doesn't wait for them): the deliveries
        // of these events to one locality are thus registered in the order
        // the events were recorded (those published in the background or as
        // heartbeats are also delivered in that order), and the decisions
        // publish_and_notify() takes on the state an event replaced can't be
        // overtaken by another publication. An hpx::mutex: recording may
        // suspend (e.g. when waiters are completed).
        hpx::mutex ordered_publications_mtx_;

        // Set by refuse_new_observers(true), see there.
        std::atomic<bool> refusing_observers_{false};

        // one-shot waiters for await_terminal(): (target, epoch) -> pending
        // promises (each paired with a deadline). Resolved and erased from this
        // map by publish_event() as soon as the corresponding target/epoch pair
        // reaches a terminal event; set to an explicit exception and erased
        // instead if that epoch is superseded first, or if its deadline passes
        // before either of those happens (see sweep_expired_waiters()).
        std::map<waiter_key, waiters_t> waiters_;

        // Earliest deadline among all waiters currently in waiters_, or
        // std::chrono::steady_clock::time_point::max() if waiters_ is empty.
        // Let sweep_expired_waiters() skip the full-map scan performed by
        // drain_expired_waiters_locked() when no waiter could possibly have
        // expired yet; kept up to date whenever waiters_ is mutated (see
        // await_terminal(), drain_expired_waiters_locked(), and
        // recompute_earliest_deadline_locked()).
        std::chrono::steady_clock::time_point earliest_deadline_ =
            (std::chrono::steady_clock::time_point::max) ();

        // Independent backstop for sweep_expired_waiters(): guarantees that
        // idle targets (whose locality sees no further await_terminal() or
        // publish_event() call) still get their expired waiters swept and
        // invalidated at or after each waiter's deadline, instead of relying
        // solely on such later activity to trigger the opportunistic sweep
        // calls. Armed/re-armed via arm_sweep_timer_locked(), see there for
        // details; drained via shutting_down_/callbacks_in_flight_ (below) in
        // the destructor before any other member is destroyed.
        hpx::util::pool_timer sweep_timer_;

        // The deadline sweep_timer_ is currently armed for, or
        // steady_clock::time_point::max() if it is not currently armed. Kept in
        // sync with sweep_timer_ under mtx_ so arm_sweep_timer_locked() can
        // tell whether the timer needs to be (re-)armed for an earlier deadline
        // than the one it is already running for.
        std::chrono::steady_clock::time_point armed_deadline_ =
            (std::chrono::steady_clock::time_point::max) ();

        // Set by cancel_all_waiters(), under mtx_, once all pending waiters
        // have been drained for shutdown; checked by await_terminal() under
        // mtx_ before it registers a new waiter, so no waiter can be added
        // after the drain and be left for the destructor to break. Never
        // reset: each runtime instance owns its own supervision_manager (a
        // runtime started later gets a fresh one), and the pre-shutdown step
        // setting this only runs once that runtime is going down, so there is
        // no point after which await_terminal() would have to work again.
        bool waiters_closed_ = false;

        // Set by start_shutdown() once this locality has started to shut
        // down, read by is_shutting_down() without any lock. Never reset, for
        // the same reason as waiters_closed_.
        std::atomic<bool> shutdown_started_{false};

        // Set by start_shutdown(true) if this locality was removed by another
        // one, read by was_removed() without any lock. Never reset, for the
        // same reason as waiters_closed_.
        std::atomic<bool> removed_{false};

        // Set by the destructor, under mtx_, before waiting for any
        // sweep_timer_callback() invocation already in flight (tracked by
        // callbacks_in_flight_) to finish; checked by sweep_timer_callback()
        // under mtx_ before it touches any other member, so a callback
        // dispatched concurrently with destruction never touches this object
        // once teardown has begun. This is needed because pool_timer::stop()
        // only cancels a not-yet-fired wait: it does not wait for an
        // already-dispatched callback invocation (sweep_timer_ is bound to a
        // raw `this`) to finish running.
        bool shutting_down_ = false;

        // Number of sweep_timer_callback() invocations currently executing. The
        // destructor waits (via shutdown_cv_) until this reaches zero after
        // setting shutting_down_, guaranteeing no invocation is still touching
        // mtx_/waiters_/etc. before the rest of this object's state starts
        // being destroyed. Mirrors agent_component::deactivate_and_wait() (see
        // agent_server.cpp). cancel_all_waiters() waits for it the same way
        // after setting waiters_closed_, so that no waiter drained by an
        // in-flight callback is still unresolved when it returns. The
        // waiters a callback drained are completed on threads of their own,
        // each of them is counted here until its promise is set.
        std::size_t callbacks_in_flight_ = 0;
        hpx::lcos::local::detail::condition_variable shutdown_cv_;
    };
}    // namespace hpx::supervision::server

HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::supervision_manager::publish_event_action,
    supervision_publish_event_action)
HPX_REGISTER_ACTION_DECLARATION(hpx::supervision::server::supervision_manager::
                                    publish_event_in_background_action,
    supervision_publish_event_in_background_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::supervision_manager::register_observer_action,
    supervision_register_observer_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::supervision_manager::unregister_observer_action,
    supervision_unregister_observer_action)
HPX_REGISTER_ACTION_DECLARATION(hpx::supervision::server::supervision_manager::
                                    register_activity_observer_action,
    supervision_register_activity_observer_action)
HPX_REGISTER_ACTION_DECLARATION(hpx::supervision::server::supervision_manager::
                                    unregister_activity_observer_action,
    supervision_unregister_activity_observer_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::supervision_manager::query_state_action,
    supervision_query_state_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::supervision_manager::await_terminal_action,
    supervision_await_terminal_action)
HPX_REGISTER_ACTION_DECLARATION(
    hpx::supervision::server::supervision_manager::remove_target_action,
    supervision_remove_target_action)
