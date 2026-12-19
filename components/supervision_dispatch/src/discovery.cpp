//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/supervision_dispatch/discovery.hpp>
#include <hpx/supervision_dispatch/dispatch_api.hpp>
#include <hpx/supervision_dispatch/registry.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::supervision {

    ////////////////////////////////////////////////////////////////////////////
    namespace {

        // Returns a client of the registry of the given locality, which
        // becomes ready once that registry's name is registered (see
        // registry::register_name()), however long that takes.
        registry find_registry(hpx::id_type const& locality)
        {
            // The symbolic-name constructor asks AGAS to be notified once the
            // name is registered (see agas::on_symbol_namespace_event()), so
            // this never fails just because the name isn't registered yet.
            // All names are kept by locality 0 (see registry_name()), so the
            // lookup never waits for a reply from the locality it is about.
            return registry(
                registry_name(hpx::naming::get_locality_id_from_id(locality)));
        }

        // Returns whether this locality knows the given one to be gone: its
        // local supervision state latched event::failed, because failure
        // detection fenced it, or because it reported the failure itself. A
        // lost locality never registers its registry name again.
        bool is_known_gone(hpx::id_type const& locality)
        {
            // query_state() with a single argument reads the state this
            // locality keeps for the target, it never talks to the locality in
            // question. A locality nothing was recorded for yields an error,
            // it isn't known to be gone then.
            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const state = hpx::supervision::query_state(locality, ec);
            return !ec && state.last_event == hpx::supervision::event::failed;
        }
    }    // namespace

    ////////////////////////////////////////////////////////////////////////////
    discovery_policy discovery_policy::all()
    {
        return {};
    }

    discovery_policy discovery_policy::none()
    {
        discovery_policy policy;
        policy.mode_ = discovery_mode::none;
        return policy;
    }

    discovery_policy discovery_policy::only(
        std::vector<hpx::id_type> localities)
    {
        discovery_policy policy;
        policy.mode_ = discovery_mode::only;
        policy.localities_ = HPX_MOVE(localities);
        return policy;
    }

    std::vector<hpx::id_type> discovery_policy::candidates() const
    {
        std::vector<hpx::id_type> result;
        switch (mode_)
        {
        case discovery_mode::all:
            // find_remote_localities() already excludes this locality
            result = hpx::find_remote_localities();
            break;

        case discovery_mode::only:
            result = localities_;
            break;

        case discovery_mode::none:
            [[fallthrough]];
        default:
            return result;
        }

        // Sort by locality id, so that the result (and the order of the peers
        // the discovery passes return) doesn't depend on the order of the
        // given localities, and drop duplicates.
        auto const by_locality_id = [](hpx::id_type const& locality) {
            return hpx::naming::get_locality_id_from_id(locality);
        };
        std::ranges::sort(result, {}, by_locality_id);
        auto const duplicates = std::ranges::unique(result, {}, by_locality_id);
        result.erase(duplicates.begin(), duplicates.end());

        // Drop this locality (only() may have been given it): a registry
        // joins peers, not itself. Drop the localities known to be gone as
        // well: a lost locality never registers its registry name again, so
        // looking it up would only hold the discovery pass for its whole
        // timeout.
        std::uint32_t const here = hpx::get_locality_id();
        std::erase_if(result, [&](hpx::id_type const& locality) {
            return by_locality_id(locality) == here || is_known_gone(locality);
        });
        return result;
    }

    ////////////////////////////////////////////////////////////////////////////
    std::vector<hpx::supervision::discovered_peer> discover_peers(
        discovery_policy const& policy,
        hpx::chrono::steady_duration const& timeout)
    {
        std::vector<hpx::id_type> const remote_localities = policy.candidates();

        std::vector<registry> registry_clients;
        registry_clients.reserve(remote_localities.size());

        // Fire off all registry lookups concurrently, up front, rather than
        // resolving them one locality at a time. All names are kept by
        // locality 0 (see registry_name()), so a lookup never waits for a
        // reply from the locality it is about.
        for (hpx::id_type const& remote_locality : remote_localities)
        {
            registry_clients.push_back(find_registry(remote_locality));
        }

        // Bound the whole pass with a single suspend/wake across every
        // candidate, rather than a per-candidate wait_for (which would cost up
        // to remote_localities.size() * timeout in the worst case). Inputs are
        // left untouched by wait_all_for, so they remain individually queryable
        // via is_ready() below regardless of the returned status.
        hpx::wait_all_for_nothrow(timeout, registry_clients);

        std::vector<hpx::supervision::discovered_peer> peers;
        peers.reserve(remote_localities.size());

        for (std::size_t i = 0; i != remote_localities.size(); ++i)
        {
            // Only include peers whose registry name resolved within the
            // timeout; a locality that never called register_name() (e.g.
            // because it has not run init_supervision() yet) is simply not
            // participating in supervision, not an error.
            if (hpx::supervision::registry& r = registry_clients[i];
                r.is_ready() && !r.has_exception())
            {
                // remote_localities[i] was only ever the starting candidate to
                // probe; the registry that actually answered is ground truth
                // for locality, so derive it from the resolved registry client
                peers.push_back(hpx::supervision::discovered_peer{
                    .locality = r.get_locality(),
                    .registry_client = HPX_MOVE(r)});
            }
        }

        return peers;
    }

    std::vector<hpx::supervision::discovered_peer> discover_peers(
        hpx::chrono::steady_duration const& timeout)
    {
        return discover_peers(discovery_policy::all(), timeout);
    }

    std::vector<discovered_peer> fan_out_join(registry const& local_registry,
        std::vector<discovered_peer> const& peers,
        hpx::chrono::steady_duration const& timeout)
    {
        std::vector<hpx::future<joined_peer>> shadow_futures;
        shadow_futures.reserve(peers.size());

        for (discovered_peer const& peer : peers)
        {
            shadow_futures.push_back(local_registry.join(peer.locality));
        }

        // Bound the join phase the same way discover_peers() bounds resolution:
        // a peer that resolved during discovery but tears down its registry_
        // mid-join (e.g. a concurrent finalize()) must not be able to hang this
        // call indefinitely. Inputs are left untouched by wait_all_for, so
        // is_ready()/has_exception() below remain individually queryable
        // regardless of the returned status.
        hpx::wait_all_for_nothrow(timeout, shadow_futures);

        std::vector<discovered_peer> joined;
        joined.reserve(shadow_futures.size());

        for (std::size_t i = 0; i != shadow_futures.size(); ++i)
        {
            hpx::future<joined_peer>& f = shadow_futures[i];

            // peers[i] is still correctly correlated with shadow_futures[i]
            // here (this loop is the only place that index pairing is used), so
            // pair the surviving peer with its locality directly rather than
            // flattening to a bare locality id and forcing every caller to
            // re-derive the pairing (ambiguous once timed-out peers are
            // dropped).
            if (f.is_ready() && !f.has_exception())
            {
                // Surface the join_epoch join() already computed, so callers
                // can dispatch directly against {peer.locality,
                // peer.join_epoch} without a redundant follow-up join() call.
                discovered_peer joined_peer_entry = peers[i];
                joined_peer_entry.join_epoch = f.get().join_epoch;
                joined.push_back(HPX_MOVE(joined_peer_entry));
                continue;
            }

            // Not (yet) successfully joined by the deadline: either the join is
            // still pending (timed out), or it already settled with an
            // exception. Either way, once this join() eventually resolves, undo
            // its registration so registry::snapshot_peers() cannot surface a
            // peer that fan_out_join() never reported as joined. leave()
            // tolerates both outcomes - its continuation checks has_exception()
            // before calling get(), so a failed join is dropped rather than
            // rethrown out of this fire-and-forget call - and evict_peer() is
            // already safe to call redundantly/late (no-op if re-joined or
            // already evicted).
            local_registry.leave(peers[i].locality, HPX_MOVE(f));
        }

        return joined;
    }

    std::vector<discovered_peer> discover_and_join(
        registry const& local_registry, discovery_policy const& policy,
        hpx::chrono::steady_duration const& timeout)
    {
        // One shared budget for discovery, join, and visibility polling.
        auto const deadline = timeout.from_now();
        auto const remaining = [&] {
            auto const now = std::chrono::steady_clock::now();
            return hpx::chrono::steady_duration(now >= deadline ?
                    std::chrono::steady_clock::duration::zero() :
                    deadline - now);
        };

        // A candidate whose registry never resolves (e.g. a locality that
        // just went away, but isn't known to be gone yet) is given up after
        // half of the budget, so the peers that did resolve can still be
        // joined. Round the half up so a positive budget never truncates to
        // zero (a zero budget stays zero).
        auto const budget = remaining().value();
        auto const lookup_deadline = std::chrono::steady_clock::now() +
            (budget + std::chrono::steady_clock::duration{1}) / 2;

        std::vector<hpx::id_type> const candidates = policy.candidates();

        // Shared with the continuations below, which may run after this call
        // returned, or never: a lookup whose name is never registered never
        // completes, its continuation stays attached to it as long as AGAS
        // waits for the name. So the continuations don't capture the local
        // registry themselves, they take it from here. Once the lookups are
        // given up (see below), the registry is released, so that a lookup
        // that never completes doesn't keep the local registry alive past
        // finalize() (and past later init() cycles).
        struct lookup_state
        {
            // Guards both members, a continuation checks the flag and takes
            // a copy of the registry as one step.
            hpx::spinlock mtx;
            registry local_registry;
            bool given_up = false;
        };
        auto const state = std::make_shared<lookup_state>();
        state->local_registry = local_registry;

        // Look up every candidate's registry and join it as soon as its own
        // name resolved, rather than waiting for all names first: a slow or
        // dead candidate must not delay the joins (and so the supervision) of
        // the others.
        std::vector<registry> lookups;
        std::vector<hpx::future<joined_peer>> joins;
        lookups.reserve(candidates.size());
        joins.reserve(candidates.size());

        for (hpx::id_type const& candidate : candidates)
        {
            registry lookup = find_registry(candidate);

            // Runs inline once the name resolved, join() only sends the
            // request, it doesn't wait for the reply.
            joins.push_back(lookup.share().then(
                hpx::launch::sync, [state](hpx::shared_future<hpx::id_type> f) {
                    // the locality of the registry that actually answered,
                    // rethrows if the lookup failed
                    hpx::id_type const peer_locality =
                        hpx::naming::get_locality_from_id(f.get());

                    registry local;
                    {
                        std::scoped_lock<hpx::spinlock> l(state->mtx);
                        if (!state->given_up)
                        {
                            local = state->local_registry;
                        }
                    }

                    if (!local)
                    {
                        // too late, discover_and_join() doesn't report this
                        // peer anymore, so it doesn't join it either
                        return hpx::make_exceptional_future<joined_peer>(
                            HPX_GET_EXCEPTION(hpx::error::future_cancelled,
                                hpx::throwmode::lightweight,
                                "hpx::supervision::discover_and_join",
                                "the registry name resolved too late"));
                    }

                    // join() only sends the request, no need to hold the lock
                    return local.join(peer_locality);
                }));
            lookups.push_back(HPX_MOVE(lookup));
        }

        // First half: wait for the lookups and the joins they started. The
        // waits are sequential, but all of them end at the same deadline, so
        // together they take no longer than that.
        for (auto& join : joins)
        {
            join.wait_until(lookup_deadline);
        }

        // Give up the lookups that are still pending, and release the
        // continuations' reference to the local registry. A continuation that
        // runs after this sees the flag and doesn't join, one that took the
        // registry before started its join, which the second half waits for.
        {
            // Moved out, so that the reference is released (which may talk
            // to AGAS) only after the lock is gone.
            registry released;
            {
                std::scoped_lock<hpx::spinlock> l(state->mtx);
                state->given_up = true;
                released = HPX_MOVE(state->local_registry);
            }
        }

        // Second half: wait for the joins whose name did resolve.
        for (std::size_t i = 0; i != joins.size(); ++i)
        {
            if (lookups[i].is_ready())
            {
                joins[i].wait_until(deadline);
            }
        }

        std::vector<discovered_peer> joined;
        joined.reserve(joins.size());

        for (std::size_t i = 0; i != joins.size(); ++i)
        {
            hpx::future<joined_peer>& f = joins[i];
            if (f.is_ready() && !f.has_exception())
            {
                joined_peer const result = f.get();
                joined.push_back(discovered_peer{.locality = result.target,
                    .registry_client = HPX_MOVE(lookups[i]),
                    .join_epoch = result.join_epoch});
                continue;
            }

            // A lookup that is still pending now was given up before its
            // continuation ran (a continuation runs only after its lookup
            // became ready), so it never joins. Waiting for it to retract a
            // join would only keep the local registry referenced for as long
            // as the lookup is pending, maybe forever. Its join future is
            // dropped instead.
            if (!lookups[i].is_ready())
            {
                continue;
            }

            // Not joined in time, or failed: retract the join once it
            // completes, as fan_out_join() does, so that
            // registry::snapshot_peers() never lists a peer this call didn't
            // report. leave() ignores a join that failed (or that was never
            // started because the name resolved too late).
            local_registry.leave(candidates[i], HPX_MOVE(f));
        }

        // A completed join() only means it settled server-side; the registry
        // component's own bookkeeping (marking the entry ready /
        // non-evicting) may not yet be reflected by the very next
        // snapshot_peers() call. snapshot_peers() only ever returns fully
        // joined, non-evicting peers, so a joined locality simply won't
        // appear in the list until that settles. Poll briefly for that
        // visibility before returning, so callers (failure_detection_loop(),
        // find_locality_for()) never observe a "joined" peer the registry
        // snapshot doesn't yet reflect.
        for (;;)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const snapshot =
                local_registry.snapshot_peers(hpx::launch::sync, ec);

            bool const all_visible = !ec &&
                std::ranges::all_of(joined, [&](discovered_peer const& peer) {
                    return std::ranges::any_of(
                        snapshot, [&](server::peer_snapshot const& p) {
                            return p.peer_locality == peer.locality &&
                                p.join_epoch == peer.join_epoch;
                        });
                });

            if (all_visible || std::chrono::steady_clock::now() >= deadline)
                break;

            hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return joined;
    }

    std::vector<discovered_peer> discover_and_join(
        registry const& local_registry,
        hpx::chrono::steady_duration const& timeout)
    {
        return discover_and_join(
            local_registry, discovery_policy::all(), timeout);
    }
}    // namespace hpx::supervision

#include <hpx/config/warnings_suffix.hpp>
