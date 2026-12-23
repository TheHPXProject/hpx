//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/supervision_dispatch/registry.hpp
/// \page hpx::supervision::registry
/// \headerfile hpx/supervision_dispatch.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>

#include <hpx/supervision_dispatch/server/registry.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::supervision {

    /// Returns the AGAS symbol name the registry hosted on the locality with
    /// the id \p locality_id is registered under (see
    /// registry::register_name()): "/0/supervision_dispatch/registry/<id>".
    ///
    /// The name is stored by the symbol namespace on locality 0 (AGAS keeps a
    /// name starting with "/<n>/" on locality n), not on the locality the
    /// registry lives on. Locality 0 hosts the AGAS root and has to be alive
    /// for any of this to work anyway, so the name stays resolvable, and
    /// removable, after the registry's own locality was lost: resolving it
    /// never has to wait for a reply from a dead locality, and a locality that
    /// evicts a lost peer can remove the name the peer could not remove
    /// itself (see registry::evict_fenced()).
    ///
    /// \param locality_id The id of the locality hosting the registry.
    ///
    /// \return The symbol name of that locality's registry.
    HPX_SUPERVISION_DISPATCH_EXPORT std::string registry_name(
        std::uint32_t locality_id);

    ///////////////////////////////////////////////////////////////////////////
    /// A registry is a lightweight, self-supervising handle for pairing with
    /// peer localities. It mirrors a peer's lifecycle state locally via join(),
    /// and can itself be discovered by name in AGAS like other
    /// supervision_dispatch components.
    class HPX_SUPERVISION_DISPATCH_EXPORT registry
      : public hpx::components::client_base<registry, server::registry>
    {
        using base_type =
            hpx::components::client_base<registry, server::registry>;

    public:
        /// Constructs an empty (not-yet-connected) registry client, suitable
        /// for later binding to an existing, remotely registered registry via
        /// the constructor taking a symbol name (see discover_peers()). Unlike
        /// the constructor below (taking the locality), this does not create a
        /// new server-side component.
        registry() = default;

        /// Constructs a registry by creating a new server-side component on the
        /// given target locality.
        ///
        /// \param target_locality The locality on which the underlying registry
        ///        component will be created.
        explicit registry(hpx::id_type const& target_locality);

        /// Connect to a peer's registry component.
        ///
        /// \param symbolic_name The symbol name of the peer's registry
        ///        component.
        explicit registry(std::string const& symbolic_name);

        /* implicit */ registry(hpx::future<hpx::id_type>&& f);

        /// Join a peer locality: create (or reuse) a local supervision state
        /// registry entry that mirrors the peer's lifecycle state, and register
        /// this registry as an observer of the peer's lifecycle/activity
        /// events.
        ///
        /// A peer that is joined already, or being joined, by another join(),
        /// by discovery or by init_params::auto_join, is not joined again: the
        /// future becomes ready with the joined_peer of that join. This is how
        /// an application that starts a locality while it runs learns when
        /// the locality has been joined, and gets the join epoch
        /// hpx::supervision::register_observer() needs. A join that succeeded
        /// doesn't tell that the peer is still supervised, though: a peer that
        /// reported a terminal event while the join registered its observers
        /// may be evicted already when the future becomes ready (it isn't
        /// listed by snapshot_peers() then). The observer registered with the
        /// join epoch learns of that event:
        ///
        /// \code
        ///     hpx::supervision::joined_peer const joined =
        ///         registry.join(new_locality).get();
        ///     // registered on new_locality itself, where its lifecycle
        ///     // events are published; blocks until it is registered
        ///     hpx::supervision::register_observer(hpx::launch::sync,
        ///         new_locality, new_locality, callback, joined.join_epoch);
        /// \endcode
        ///
        /// Every join() holds a reference to the peer's entry; leave() releases
        /// it, and the peer is left once the last reference is released.
        ///
        /// The join completes once the observers are registered. The peer's
        /// lifecycle state at that time is mirrored when its notification
        /// arrives (see hpx::supervision::register_observer()), which may be
        /// after the join completed: until then the local state may not show
        /// yet that the peer has reached a terminal state, as it may not for
        /// any later transition until that is mirrored. The admission check
        /// on the peer itself is authoritative.
        ///
        /// \param peer_locality The peer locality to join.
        ///
        /// \return A future that becomes ready with the local supervision state
        ///         and the peer dispatch target.
        hpx::future<joined_peer> join(hpx::id_type const& peer_locality) const;

        /// \copydoc join(hpx::id_type const&) const
        ///
        /// \param peer_locality The peer locality to join.
        /// \param ec Used to hold the error code that results from the
        ///           operation instead of throwing an exception on failure.
        ///
        /// \return The local shadow identifier and the peer dispatch target.
        joined_peer join(hpx::launch::sync_policy,
            hpx::id_type const& peer_locality,
            hpx::error_code& ec = hpx::throws) const;

        /// Returns a point-in-time snapshot of all fully joined, non-evicting
        /// peers held by the underlying registry component.
        ///
        /// \return A future that becomes ready with one peer_snapshot per
        ///         peer that is fully joined and not pending eviction.
        hpx::future<std::vector<server::peer_snapshot>> snapshot_peers() const;

        /// \copydoc snapshot_peers() const
        ///
        /// \param ec Used to hold the error code that results from the
        ///           operation instead of throwing an exception on failure.
        ///
        /// \return One peer_snapshot per peer that is fully joined and not
        ///         pending eviction.
        std::vector<server::peer_snapshot> snapshot_peers(
            hpx::launch::sync_policy, hpx::error_code& ec = hpx::throws) const;

        /// Attaches a fire-and-forget continuation to a not-yet-ready join()
        /// future so that, once it settles, its registration is retracted via
        /// leave() rather than left to persist unreported.
        ///
        /// Used by fan_out_join() for any join() that did not complete within
        /// its wait_all_for_nothrow() timeout: the join is silently excluded
        /// from that call's returned discovered_peer list, so this ensures its
        /// eventual side effects on the registry are discarded too, keeping
        /// "dropped means dropped" true for snapshot_peers() as well.
        /// Exceptions from the underlying join() are swallowed here (nothing to
        /// retract).
        ///
        /// \param peer_locality The peer locality to leave.
        /// \param f The pending join() future to watch and, on success, undo.
        void leave(hpx::id_type const& peer_locality,
            hpx::future<joined_peer>&& f) const;

        /// Releases the reference to the peer's entry that a join() took (see
        /// join()). The peer is left once the last reference is released: its
        /// local supervision state is forgotten, and this registry no longer
        /// observes it. A peer that was evicted meanwhile (failure detection
        /// fenced it), or that was left and joined again since (it has a new
        /// entry, see joined_peer::generation), isn't affected: there is
        /// nothing of this join left to release. A peer that only started a
        /// new lifecycle since keeps its entry, at a newer join epoch, and
        /// the reference is released all the same.
        ///
        /// \param peer_locality The peer locality to leave.
        /// \param joined What the join() returned.
        ///
        /// \return A future that becomes ready once the reference has been
        ///         released (and the peer left, if it was the last one).
        hpx::future<void> leave(
            hpx::id_type const& peer_locality, joined_peer const& joined) const;

        /// Removes a joined peer whose local supervision state has latched a
        /// terminal event without the peer reporting one, i.e. one that
        /// failure detection fenced, keeping that state so the peer stays
        /// fenced. Fire-and-forget: the removal unregisters this registry's
        /// observers on the peer's locality, which may no longer be
        /// reachable, so the caller does not wait for it.
        ///
        /// If the peer doesn't answer the unregistration of the observers
        /// either, i.e. it was lost, the removal also unregisters the peer's
        /// registry name (see registry_name()), which the lost peer can't do
        /// itself anymore, so that discover_peers() calls made later, by any
        /// locality, don't find the dead registry. A fenced peer that answers
        /// is alive and keeps its name. One that is alive but can't answer
        /// (only its connection to this locality broke) loses its name, but
        /// its heartbeat binds it again within about one heartbeat interval,
        /// if it runs supervision dispatch (hpx::supervision::init()). A
        /// registry whose name was registered without init() (see
        /// register_name()) has no heartbeat, nothing binds its name again
        /// then.
        ///
        /// \param peer_locality The peer locality to remove.
        /// \param generation The server::peer_snapshot::generation of the
        ///        entry to remove; a no-op if \p peer_locality has since been
        ///        evicted, or left and joined again.
        void evict_fenced(
            hpx::id_type const& peer_locality, std::uint64_t generation) const;

        /// Register this registry's id with AGAS under the name
        /// registry_name() returns for the locality that actually hosts its
        /// underlying server component (derived from the component's own id
        /// via hpx::naming::get_locality_id_from_id(), not the ambient
        /// hpx::get_locality_id() of the caller). The name is kept by
        /// locality 0 (see registry_name()), so resolving it is unaffected by
        /// failures of any locality other than locality 0, including the one
        /// the registry lives on. May only be called once per registry
        /// instance, mirroring the call-once contract of the underlying
        /// client_base::register_as().
        ///
        /// \return A future that becomes ready with `true` if the name was
        ///         registered successfully, `false` otherwise.
        hpx::future<bool> register_name();

        /// \copydoc register_name()
        ///
        /// \param ec Used to hold the error code that results from the
        ///           operation instead of throwing an exception on failure.
        /// \return `true` if the name was registered successfully, `false`
        ///         otherwise.
        bool register_name(
            hpx::launch::sync_policy, hpx::error_code& ec = hpx::throws);

        /// Remove this registry's AGAS name registration again, using the name
        /// most recently established by register_name() (retrieved via
        /// registered_name(), the single source of truth client_base already
        /// maintains for it). Calling this explicitly is safe even though
        /// destroying this registry also unregisters its name automatically
        /// (client_base::register_as()'s default manage_lifetime=true): the
        /// redundant unregister attempt on destruction is a silent no-op.
        ///
        /// \return A future that becomes ready with the id that was registered
        ///         under the removed name.
        hpx::future<hpx::id_type> unregister_name() const;

        /// \copydoc unregister_name()
        ///
        /// \param ec Used to hold the error code that results from the
        ///           operation instead of throwing an exception on failure.
        /// \return The id that was registered under the removed name.
        hpx::id_type unregister_name(
            hpx::launch::sync_policy, hpx::error_code& ec = hpx::throws) const;

        /// Returns the id of the locality that actually hosts this
        /// registry's underlying server-side component
        ///
        /// \return The id of the locality hosting this registry.
        hpx::id_type get_locality() const;
    };
}    // namespace hpx::supervision

#include <hpx/config/warnings_suffix.hpp>
