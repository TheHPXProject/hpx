//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \page hpx::supervision::supervision_manager
/// \file hpx/supervision/supervision_manager.hpp
/// \headerfile hpx/supervision.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/runtime_configuration.hpp>

#include <hpx/supervision/server/supervision_manager.hpp>
#include <hpx/supervision/supervision_fwd.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <memory>
#include <optional>
#endif

namespace hpx::supervision {

    ////////////////////////////////////////////////////////////////////////////
    /// Coordinates supervised components across the HPX runtime.
    class supervision_manager
    {
    public:
        explicit supervision_manager(util::runtime_configuration const& ini);

        /// \brief Publishes a lifecycle event for target, mutating its
        ///        supervision state, resolving any pending
        ///        await_terminal() waiters affected by the transition, and
        ///        invoking any registered lifecycle and activity observers
        ///        for target.
        ///
        /// \param target Target whose supervision state is updated. Must
        ///               live on this locality.
        /// \param ev Lifecycle event to apply.
        /// \param epoch Epoch associated with \p ev.
        /// \param ec Error code receiving the operation result.
        ///
        /// \returns The result of applying \p ev to target's state.
        publish_result publish_event(hpx::id_type const& target, event ev,
            std::uint64_t epoch = 0, hpx::error_code& ec = throws) const;

        /// Publish a self-join event synchronously with its registry reservation.
        publish_result publish_registry_event(hpx::id_type const& target,
            event ev, std::uint64_t epoch, std::uint64_t reservation,
            hpx::error_code& ec) const;

        /// \cond NOINTERNAL
        /// \brief Records a lifecycle event for target like publish_event(),
        ///        and returns once it is recorded; the observers are notified
        ///        in the background.
        ///
        /// Internal, not part of the public supervision API. See
        /// server::supervision_manager::publish_event_tracked().
        ///
        /// \param target Target whose supervision state is updated. Must
        ///               live on this locality.
        /// \param ev Lifecycle event to apply.
        /// \param epoch Epoch associated with \p ev.
        /// \param ec Error code receiving the operation result.
        /// \param overtake See
        ///        server::supervision_manager::publish_event_tracked().
        ///
        /// \returns The result of applying \p ev to target's state, and a
        ///          future that becomes ready once all observers got the event
        ///          (valid only if it was applied).
        server::supervision_manager::tracked_publication publish_event_tracked(
            hpx::id_type const& target, event ev, std::uint64_t epoch,
            hpx::error_code& ec = throws, bool overtake = false,
            std::uint64_t reservation = 0,
            std::optional<std::uint64_t> probe_generation = {}) const;
        /// \endcond

        /// \brief Publishes a non-terminal event as a sign of life of
        ///        target, without waiting for its observers.
        ///
        /// Does the same as publish_event() otherwise. The observers on a
        /// locality that hasn't replied to all earlier events of target yet
        /// are skipped (it may have crashed), so \p ev must be published
        /// again and again. If this is the first event of target, the
        /// activity observers are notified asynchronously. Later activity
        /// notifications for target may be asynchronous as well then.
        ///
        /// \param target Target whose supervision state is updated. Must
        ///               live on this locality.
        /// \param ev Lifecycle event to apply, must not be terminal.
        /// \param epoch Epoch associated with \p ev.
        /// \param ec Error code receiving the operation result.
        ///
        /// \returns The result of applying \p ev to target's state.
        publish_result publish_heartbeat(hpx::id_type const& target, event ev,
            std::uint64_t epoch, hpx::error_code& ec = throws,
            std::uint64_t reservation = 0) const;

        /// \brief Mutates target's supervision state the same way
        ///        publish_event() does, resolving any pending
        ///        await_terminal() waiters affected by the transition,
        ///        but without invoking registered lifecycle or activity
        ///        observers.
        ///
        /// Intended purely as a state write for consumers of
        /// query_state()/check_admission()/await_terminal(); it is not a
        /// notification mechanism. In particular, calling this from within
        /// a lifecycle observer callback registered for \p target does not
        /// re-invoke that observer, unlike publish_event().
        ///
        /// \param target Target whose supervision state is updated. Must
        ///               live on this locality.
        /// \param ev Lifecycle event to apply.
        /// \param epoch Epoch associated with \p ev.
        /// \param ec Error code receiving the operation result.
        ///
        /// \param reservation Registry generation that owns the mirror, or
        ///                    zero for an independent publication.
        /// \returns The result of applying \p ev to target's state.
        publish_result publish_event_no_notify(hpx::id_type const& target,
            event ev, std::uint64_t epoch = 0, hpx::error_code& ec = throws,
            std::uint64_t reservation = 0) const;

        lifecycle_state query_state(
            hpx::id_type const& target, hpx::error_code& ec = throws) const;

        hpx::id_type register_observer(hpx::id_type const& target,
            hpx::id_type const& agent,
            std::uint64_t epoch_filter = static_cast<std::uint64_t>(-1),
            hpx::error_code& ec = throws) const;

        void unregister_observer(hpx::id_type const& observer_handle,
            hpx::error_code& ec = throws) const;

        /// \brief Clears all locally tracked state for \p target.
        ///
        /// \param target Target whose local supervision state is removed.
        /// \param ec Error code receiving the operation result.
        void remove_target(
            hpx::id_type const& target, hpx::error_code& ec = throws) const;

        /// Reserve the shared local shadow for a registry entry before
        /// registering its observers. Repeated joins of that entry share
        /// the reservation.
        /// Return the observed lifecycle and write its reservation generation.
        /// Explicit removal invalidates that generation. Subsequent entries
        /// acquire the replacement independently of older entries.
        std::optional<lifecycle_state> acquire_registry_target(
            hpx::id_type const& target, std::uint64_t& reservation) const;

        /// A successful join supersedes a pending rollback of its epoch.
        /// Returns false if explicit removal invalidated the reservation.
        bool commit_registry_target(hpx::id_type const& target,
            std::uint64_t reservation, std::uint64_t epoch) const;

        /// Fence the failed join only while it is the peer's sole registry.
        bool fail_exclusive_registry_target(hpx::id_type const& target,
            std::uint64_t reservation, std::uint64_t epoch) const;

        /// Release a registry entry's reservation. The last release removes
        /// a nonterminal shadow. Rollback can preserve a record that
        /// predated the first reservation. Terminal shadows retain the last
        /// epoch for a later rejoin.
        void release_registry_target(hpx::id_type const& target,
            std::uint64_t reservation, bool preserve_record,
            hpx::error_code& ec = throws) const;

        // Register an agent to be notified of activation/deactivation
        // transitions across all targets tracked by this locality's supervision
        // manager. Unlike register_observer(), this is deliberately
        // locality-scoped rather than target-scoped: it takes no `target`
        // parameter by design. Registration will replay an `already_active`
        // notification for every currently-tracked active target. That replay
        // must appear to happen atomically with subscription, i.e. under the
        // same lock that guards the tracked-target set, so that no transition
        // is missed or duplicated across the replay/subscribe boundary.
        hpx::id_type register_activity_observer(hpx::id_type const& agent,
            std::uint64_t epoch_filter = static_cast<std::uint64_t>(-1),
            hpx::error_code& ec = throws) const;

        // Unregister a handle previously returned by
        // register_activity_observer(). As with unregister_observer(), no
        // orphaned callbacks fire after this call completes. `handle` must have
        // been obtained from register_activity_observer(), not from
        // register_observer(); passing a handle from the latter, or one that
        // was never returned by either registration API, is rejected with
        // hpx::error::bad_parameter.
        void unregister_activity_observer(hpx::id_type const& observer_handle,
            hpx::error_code& ec = throws) const;

        /// \brief Unconditionally clears all locally tracked state.
        ///
        /// Removes every target this locality's supervision manager
        /// currently tracks, as if remove_target() had been called for each
        /// of them. Local-only: unlike remove_target(), this is not exposed
        /// as a remote action. A no-op if nothing is currently tracked.
        ///
        /// \note This is meant for teardown of this locality's supervision
        ///       state at shutdown. After tidy() has been called, remote
        ///       activity agents are no longer waited for or notified.
        ///
        /// \param ec Error code receiving the operation result.
        void tidy(hpx::error_code& ec = throws) const;

        /// \brief Invalidates every pending await_terminal() waiter.
        ///
        /// Sets each waiter still registered with this locality's
        /// supervision manager to an hpx::error::invalid_status exception,
        /// whether or not its target is tracked, and makes later
        /// await_terminal() calls that would register a new waiter fail with
        /// the same error. Run as a pre-shutdown function, so the waiters'
        /// continuations execute while the runtime is still active.
        /// Local-only, not exposed as a remote action.
        ///
        /// \note This is meant for runtime shutdown only: it is registered as
        ///       a pre-shutdown function by the runtime itself, and must not
        ///       be called by applications, as it permanently closes
        ///       await_terminal() on this locality.
        ///
        /// \param ec Error code receiving the operation result.
        void cancel_all_waiters(hpx::error_code& ec = throws) const;

        /// \brief Records that this locality has started to shut down.
        ///
        /// Called by the runtime as soon as this locality learns that the
        /// application is shutting down, before any pre-shutdown function
        /// runs: on the root locality when hpx::finalize() starts shutting
        /// down all localities, on every other locality when the first
        /// termination detection token arrives, and on any locality when it
        /// stops. Idempotent and local-only.
        ///
        /// \note This is meant for runtime shutdown only, applications must
        ///       not call it.
        ///
        /// \param removed Whether this locality has been removed by another
        ///                one (hpx::force_disconnect()), see was_removed().
        void start_shutdown(bool removed = false) const noexcept;

        /// \brief Returns whether this locality has started to shut down,
        ///        see start_shutdown().
        ///
        /// Long-running supervision services check this to end on their
        /// own: an HPX thread that keeps running would keep the runtime's
        /// termination detection from ever finishing, or a stopping locality
        /// from ever stopping.
        [[nodiscard]] bool is_shutting_down() const noexcept;

        /// \brief Returns whether this locality shuts down because another
        ///        one removed it with hpx::force_disconnect(), see
        ///        start_shutdown().
        ///
        /// A removed locality can't reach the other localities anymore, so
        /// services shutting down with the runtime skip their remote calls.
        [[nodiscard]] bool was_removed() const noexcept;

        /// \brief Refuses (or accepts again) new observers.
        ///
        /// While refused, registering a per-target observer
        /// (register_observer()) or an activity observer
        /// (register_activity_observer()) with this locality's supervision
        /// manager fails with hpx::error::service_unavailable, also for
        /// requests coming from other localities. Observers registered before
        /// are still notified. Used by a locality that starts leaving (see
        /// hpx::supervision::finalize()), so that no new observer has to be
        /// waited for while it leaves. Local-only, not exposed as a remote
        /// action.
        ///
        /// \param refuse Whether to refuse new observers from now on.
        /// \param ec     Error code receiving the operation result.
        void refuse_new_observers(
            bool refuse, hpx::error_code& ec = throws) const;

        hpx::future<lifecycle_state> await_terminal(hpx::id_type const& target,
            std::uint64_t epoch = 0,
            std::chrono::steady_clock::duration timeout =
                (std::chrono::steady_clock::duration::max) ()) const;

        dispatch_outcome check_admission(
            hpx::id_type const& target, std::uint64_t epoch = 0) const noexcept;

        // Helper functions
        void register_server_instance(error_code& ec = throws) const;
        void unregister_server_instance(error_code& ec = throws) const;

        static naming::gid_type get_service_instance(
            naming::gid_type const& dest, error_code& ec = throws);
        static naming::gid_type get_service_instance(
            std::uint32_t service_locality_id);

        static naming::gid_type get_service_instance(hpx::id_type const& dest)
        {
            return get_service_instance(dest.get_gid());
        }

    private:
        std::unique_ptr<server::supervision_manager> server_{};
    };

}    // namespace hpx::supervision
