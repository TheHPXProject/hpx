//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/supervision_dispatch/discovery.hpp
/// \page hpx::supervision::discovery_policy
/// \page hpx::supervision::discover_peers
/// \page hpx::supervision::fan_out_join
/// \page hpx::supervision::discover_and_join
/// \headerfile hpx/supervision_dispatch.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/timing.hpp>

#include <hpx/supervision_dispatch/export_definitions.hpp>
#include <hpx/supervision_dispatch/registry.hpp>

#include <chrono>
#include <cstdint>
#include <limits>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::supervision {

    // Default bound for discover_peers(): matches the supervision module's own
    // default await_terminal() timeout (see default_await_terminal_timeout_ms
    // in supervision_manager_server.cpp) - long enough to absorb AGAS/
    // peer-startup jitter, short enough to keep a one-time discovery pass cheap
    // and bounded.
    inline constexpr std::chrono::milliseconds default_discovery_timeout{60000};

    // Locality discovered_peer::join_epoch value meaning "never joined" (see
    // below). Deliberately distinct from any real join epoch: a successful
    // registry::join() can legitimately return an epoch of 0 for a peer
    // whose epoch counter is still at its initial value (see
    // registry_server.cpp's seed_epoch), so 0 cannot double as "unjoined"
    // without misclassifying that peer as invalid.
    inline constexpr std::uint64_t unjoined_epoch =
        (std::numeric_limits<std::uint64_t>::max)();

    // A peer whose supervision_dispatch registry name (see
    // registry::register_name()) was successfully resolved by discover_peers().
    struct discovered_peer
    {
        // The peer's locality
        hpx::id_type locality;

        registry registry_client;

        // The epoch this peer was joined at, as returned by the
        // local_registry.join(peer_locality) call that fan_out_join()/
        // discover_and_join() already perform internally. Left at its default
        // (unjoined_epoch) for peers returned by discover_peers() alone, which
        // never calls join(). Together with locality - which is already the
        // same value as joined_peer::target - this carries everything
        // dispatch_work() needs to fence a call against this peer, without
        // requiring a separate join() call at the use site.
        std::uint64_t join_epoch = unjoined_epoch;

        // The registry entry the join holds, as returned by that join() call
        // (joined_peer::generation), so that the join can be left again with
        // registry::leave() (see joined()). Left at 0, which no entry has,
        // for peers returned by discover_peers() alone.
        std::uint64_t generation = 0;

        // \return What the join() of this peer returned, for
        //         registry::leave() and dispatch_work().
        [[nodiscard]] joined_peer joined() const
        {
            return {.target = locality,
                .join_epoch = join_epoch,
                .generation = generation};
        }
    };

    /// The selections a discovery_policy can make, see there.
    enum class discovery_mode : std::uint8_t
    {
        /// Every remote locality (hpx::find_remote_localities()).
        all,

        /// No locality at all.
        none,

        /// Only the localities given to discovery_policy::only().
        only
    };

    /// Selects the localities a discovery pass (discover_peers(),
    /// discover_and_join(), init()) looks for peer registries on.
    ///
    /// The default discovers every remote locality, which is what discovery
    /// always did. A locality that is started while the application runs
    /// (e.g. with hpx::components::process::launch_connecting_locality()) can
    /// instead discover only the locality that supervises it, typically
    /// locality 0, and so neither waits for nor joins the registries of
    /// localities it has nothing to do with:
    ///
    /// \code
    ///     hpx::supervision::init(hpx::launch::sync,
    ///         {.discovery = hpx::supervision::discovery_policy::only(
    ///              {hpx::find_root_locality()})});
    /// \endcode
    ///
    /// Whatever the selection, a discovery pass never looks at this locality
    /// itself, and skips the localities known to be lost: those whose local
    /// supervision state (see query_state()) latched event::failed and whose
    /// registry name is not registered, see discover_peers().
    class HPX_SUPERVISION_DISPATCH_EXPORT discovery_policy
    {
    public:
        // A policy is made by all(), none() or only(). It has no default
        // constructor, so that an empty braced list can't make one:
        // discover_peers({}) and discover_and_join(registry, {}) then call
        // the overloads taking a timeout (a zero one), as before the
        // overloads taking a policy were added. (An explicit default
        // constructor isn't enough: copy-list-initialization considers
        // explicit constructors as well, which made those calls ambiguous.)

        /// \return A policy discovering every remote locality (the default).
        [[nodiscard]] static discovery_policy all();

        /// \return A policy discovering no locality at all. init() then joins
        ///         nobody by itself; peers can still be joined later, e.g.
        ///         with registry::join() or init_params::auto_join.
        [[nodiscard]] static discovery_policy none();

        /// \param localities The localities to discover. This locality and
        ///        duplicates are ignored, and so is the order.
        ///
        /// \return A policy discovering only the given \a localities.
        [[nodiscard]] static discovery_policy only(
            std::vector<hpx::id_type> localities);

        /// \return Which localities this policy selects.
        [[nodiscard]] discovery_mode mode() const noexcept
        {
            return mode_;
        }

        /// \return The localities given to only(), empty for the other modes.
        [[nodiscard]] std::vector<hpx::id_type> const& localities()
            const noexcept
        {
            return localities_;
        }

        /// Returns the localities a discovery pass following this policy
        /// looks at right now: the selected remote localities, without this
        /// locality, duplicates, and the localities known to be lost (see
        /// discover_peers()), in ascending order of their locality ids.
        ///
        /// Whether a locality whose local supervision state latched
        /// event::failed is lost is asked of locality 0 (whether its registry
        /// name is registered). Those requests are sent all at once and waited
        /// for no longer than \a timeout; a locality whose answer didn't
        /// arrive in time is left out, as it isn't known to be back.
        ///
        /// \param timeout  The maximum duration to wait for the answers of
        ///                 locality 0.
        ///
        /// \return The localities to look for peer registries on.
        [[nodiscard]] std::vector<hpx::id_type> candidates(
            hpx::chrono::steady_duration const& timeout = std::chrono::seconds(
                10)) const;

    private:
        explicit discovery_policy(discovery_mode const mode) noexcept
          : mode_(mode)
        {
        }

        discovery_mode mode_ = discovery_mode::all;
        std::vector<hpx::id_type> localities_;
    };

    /// Performs a one-time discovery pull for supervision_dispatch peers:
    /// concurrently resolves the registry name (see registry_name() and
    /// register_name()) of every locality \a policy selects (see
    /// discovery_policy::candidates(), which never includes this locality),
    /// bounded by a single wait for \a timeout across all candidates.
    ///
    /// All registry names are kept by locality 0, so resolving one never
    /// waits for a reply from the locality it belongs to. Localities whose
    /// local supervision state (see query_state()) latched event::failed and
    /// whose registry name is not registered, i.e. ones this locality knows
    /// to be lost, are skipped up front: a lost locality never registers its
    /// name again, so they would only hold this call for its whole
    /// \a timeout. A locality whose state latched event::failed, but whose
    /// name is registered (it was fenced here while still alive, or it was
    /// initialized again since), is looked up as any other: a join that
    /// creates its registry entry anew clears the latched state (one that
    /// reuses an entry still in place, fenced but not evicted yet, leaves
    /// it, see registry::join()).
    ///
    /// Because constructing a registry client from a symbolic name (see
    /// client_base's symbolic-name constructor) waits/resolves once the symbol
    /// is bound rather than failing fast on one that is not (yet) registered,
    /// localities that never called register_name() (e.g. because they have not
    /// run init_supervision() yet) would otherwise hang this call indefinitely.
    /// Instead, once \a timeout elapses, only the candidates whose registry
    /// client was resolved by then (checked via the non-blocking is_ready())
    /// are returned; every other candidate is simply excluded as not currently
    /// participating in supervision - discover_peers() itself never fails or
    /// throws on their account.
    ///
    /// \param policy   Selects the localities to look at.
    /// \param timeout  The maximum duration to wait, across all candidates
    ///                 combined, for their registry names to resolve.
    ///
    /// \return         The peers whose registry client was resolved within \a
    ///                 timeout, as discovered_peer values carrying the
    ///                 hpx::id_type locality it is pinned to.
    HPX_SUPERVISION_DISPATCH_EXPORT
    std::vector<discovered_peer> discover_peers(discovery_policy const& policy,
        chrono::steady_duration const& timeout = default_discovery_timeout);

    /// Performs a one-time discovery pull for supervision_dispatch peers on
    /// every remote locality, the same as
    /// discover_peers(discovery_policy::all(), timeout).
    ///
    /// \param timeout  The maximum duration to wait, across all candidates
    ///                 combined, for their registry names to resolve.
    ///
    /// \return         The peers whose registry client was resolved within \a
    ///                 timeout.
    HPX_SUPERVISION_DISPATCH_EXPORT
    std::vector<discovered_peer> discover_peers(
        chrono::steady_duration const& timeout = default_discovery_timeout);

    /// Reactively fans out join() calls from \a local_registry to every peer in
    /// \a peers (typically the result of a prior discover_peers() call):
    /// for each entry, this calls `local_registry.join(peer.locality)`.
    ///
    /// This reuses registry::join()'s existing reservation/idempotency
    /// machinery unchanged (see server::registry::reserve_ownership()) rather
    /// than duplicating any of it, so calling fan_out_join() more than once
    /// with (partially) overlapping peer lists - or racing with an inbound
    /// join() call from one of those same peers, e.g. because that peer is
    /// concurrently running its own fan_out_join() against this locality - is
    /// safe and never creates more than one registry entry per peer locality.
    ///
    /// fan_out_join() itself is reactive only: it performs exactly one round of
    /// join() calls for the given \a peers and starts no background/polling
    /// activity of its own.
    ///
    /// \param local_registry The registry to join every peer in \a peers to.
    /// \param peers          The peers to join, typically returned by a prior
    ///                       discover_peers() call.
    /// \param timeout  The maximum duration to wait, across all peers
    ///                 combined, for their join() calls to settle. Peers whose
    ///                 join() has not settled (or failed) within this bound are
    ///                 silently dropped from the result, rather than hanging or
    ///                 throwing.
    ///
    /// \return The discovered_peer values (locality + join_epoch) for peers
    ///         whose join() calls settled successfully within \a timeout, in
    ///         the same relative order as \a peers (with unsuccessful/
    ///         timed-out peers omitted, rather than left as gaps). Each
    ///         returned discovered_peer::join_epoch is populated from the
    ///         corresponding join() call, so callers can dispatch against
    ///         `{peer.locality, peer.join_epoch}` directly, without needing a
    ///         separate join() call to obtain it.
    HPX_SUPERVISION_DISPATCH_EXPORT std::vector<discovered_peer> fan_out_join(
        registry const& local_registry,
        std::vector<discovered_peer> const& peers,
        chrono::steady_duration const& timeout = default_discovery_timeout);

    /// Performs a single reactive discovery-and-join pass for
    /// supervision_dispatch peers: looks up the pinned registry name of every
    /// locality \a policy selects (see discovery_policy::candidates(), which
    /// never includes this locality and skips the localities known to be
    /// gone, see discover_peers()), and joins each of them to \a
    /// local_registry as soon as its own name resolved.
    ///
    /// Each candidate is looked up and joined on its own: a join does not
    /// wait for the names of the other candidates to resolve, so one slow or
    /// dead candidate doesn't delay the joins of the others, whose lifecycle
    /// events are mirrored as soon as their join completed. Only this call
    /// itself returns once all candidates are joined or \a timeout is used
    /// up, and so does whatever waits for it: init() starts the failure
    /// detection and heartbeat loops only after its discovery pass returned.
    /// A candidate whose name has not resolved within the first half of \a
    /// timeout is given up (if its name resolves later, it is not joined
    /// anymore), so that the candidates that did resolve still have the
    /// second half for their joins. A candidate given up keeps no reference
    /// to \a local_registry, even if its name never resolves.
    ///
    /// discover_and_join() introduces no state, polling thread, timer, or
    /// repeated broadcast of its own - each call is bounded to a single round
    /// of resolution/join calls. Because the joins reuse registry::join()'s
    /// existing reservation/idempotency machinery unchanged (see
    /// server::registry::reserve_ownership()), calling discover_and_join()
    /// more than once - whether to pick up newly started peers or purely by
    /// accident - is safe and never creates more than one registry entry per
    /// peer locality; repeated invocations simply return the (stable) join
    /// epochs already owned for peers that were previously joined. Joins that
    /// did not complete within \a timeout are retracted once they do (see
    /// registry::leave()), the same as fan_out_join() does. Whether a lookup
    /// or join completed within \a timeout is decided when its result is
    /// handed on, so one that completes just before the deadline may count
    /// as late if a thread is delayed by the scheduler in between; it is then
    /// treated as a late one. The result never lists a peer that isn't
    /// joined.
    ///
    /// \param local_registry The registry to join every discovered peer to.
    /// \param policy         Selects the localities to look at.
    /// \param timeout        The maximum duration this call takes: the names
    ///                       get the first half of it to resolve, the joins
    ///                       and the wait until they are visible in
    ///                       registry::snapshot_peers() the rest.
    ///
    /// \return The discovered_peer value that \a local_registry created (or
    ///         already had) for each peer discovered and successfully joined
    ///         within \a timeout, in ascending order of their locality ids
    ///         (the order of discovery_policy::candidates()).
    HPX_SUPERVISION_DISPATCH_EXPORT std::vector<discovered_peer>
    discover_and_join(registry const& local_registry,
        discovery_policy const& policy,
        chrono::steady_duration const& timeout = default_discovery_timeout);

    /// Performs a single reactive discovery-and-join pass for
    /// supervision_dispatch peers on every remote locality, the same as
    /// discover_and_join(local_registry, discovery_policy::all(), timeout).
    ///
    /// \param local_registry The registry to join every discovered peer to.
    /// \param timeout        The maximum duration this call takes, see
    ///                       above.
    ///
    /// \return The discovered_peer value that \a local_registry created (or
    ///         already had) for each peer discovered and successfully joined
    ///         within \a timeout.
    HPX_SUPERVISION_DISPATCH_EXPORT std::vector<discovered_peer>
    discover_and_join(registry const& local_registry,
        chrono::steady_duration const& timeout = default_discovery_timeout);

}    // namespace hpx::supervision

#include <hpx/config/warnings_suffix.hpp>
