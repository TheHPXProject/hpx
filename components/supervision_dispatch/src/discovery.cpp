//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>

#include <hpx/supervision_dispatch/discovery.hpp>
#include <hpx/supervision_dispatch/dispatch_api.hpp>
#include <hpx/supervision_dispatch/registry.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::supervision {

    std::vector<hpx::supervision::discovered_peer> discover_peers(
        hpx::chrono::steady_duration const& timeout)
    {
        // One deadline for the whole pass, the name checks below included.
        std::chrono::steady_clock::time_point const deadline =
            timeout.from_now();

        // Skip the localities this locality already knows to be lost: their
        // local supervision state latched event::failed, because failure
        // detection fenced them, or because they reported the failure
        // themselves, and their registry name is not registered. A lost
        // locality never registers its name again, so looking it up would
        // only hold this whole pass for its full timeout. query_state() only
        // reads the local state, it never talks to the locality in question.
        //
        // The latched state alone doesn't tell, though: this locality may
        // have fenced a peer that is still alive (it was only slow), or one
        // that failed and was initialized again since. Such a peer has its
        // name registered, and joining it is what clears the latched state
        // here (see registry::join()), so it is kept. Whether the name is
        // registered is asked once, without waiting for it to be registered,
        // and only for the localities whose state latched event::failed. The
        // requests (to locality 0) are sent all at once, and waited for no
        // longer than the deadline of the whole pass: a locality whose answer
        // didn't arrive by then is skipped, as it isn't known to be back.
        std::vector<hpx::id_type> const candidates =
            hpx::find_remote_localities();

        // The registry clients of all candidates that are looked up, see
        // below.
        std::vector<registry> registry_clients;
        registry_clients.reserve(candidates.size());

        // the pending name checks, an invalid future where none is needed
        std::vector<hpx::future<hpx::id_type>> name_checks(candidates.size());
        for (std::size_t i = 0; i != candidates.size(); ++i)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const state = hpx::supervision::query_state(candidates[i], ec);
            if (ec || state.last_event != hpx::supervision::event::failed)
            {
                // Not known to be lost: start the lookup of its registry
                // right away, rather than after the name checks below. A name
                // check may take until the deadline of the whole pass, and a
                // lookup started only then would have no time left to
                // complete: a registered, reachable peer would be dropped.
                //
                // The lookups are all sent at once, rather than resolved one
                // locality at a time. All names are kept by locality 0 (see
                // registry_name()), so a lookup never waits for a reply from
                // the locality it is about.
                registry_clients.emplace_back(registry_name(
                    hpx::naming::get_locality_id_from_id(candidates[i])));
                continue;
            }

            hpx::detail::try_catch_exception_ptr(
                [&] {
                    name_checks[i] = hpx::agas::resolve_name(registry_name(
                        hpx::naming::get_locality_id_from_id(candidates[i])));
                },
                [&](std::exception_ptr const&) {
                    // The request couldn't even be sent: the locality isn't
                    // known to be back, skip it.
                    name_checks[i] = hpx::make_ready_future(hpx::invalid_id);
                });
        }

        for (std::size_t i = 0; i != candidates.size(); ++i)
        {
            hpx::future<hpx::id_type>& check = name_checks[i];
            if (!check.valid())
            {
                continue;    // its lookup was started above
            }

            // An unregistered name resolves to an invalid id. Skip the
            // locality if resolving the name failed, or didn't finish in time.
            if (check.wait_until(deadline) != hpx::future_status::ready ||
                check.has_exception())
            {
                continue;
            }

            // The name check resolved the registry's id already, so the client
            // is made from it, instead of looking the name up a second time.
            if (hpx::id_type id = check.get())
            {
                registry_clients.emplace_back(
                    hpx::make_ready_future(HPX_MOVE(id)));
            }
        }

        // Bound the whole pass with a single suspend/wake across every
        // candidate, rather than a per-candidate wait_for (which would cost up
        // to registry_clients.size() * timeout in the worst case). Inputs are
        // left untouched by wait_all_for, so they remain individually queryable
        // via is_ready() below regardless of the returned status.
        //
        // The name checks above may have used up part of the timeout, only
        // what is left of it is given to the lookups. They were started
        // before the name checks, so they had that time as well.
        auto const now = std::chrono::steady_clock::now();
        hpx::wait_all_for_nothrow(
            hpx::chrono::steady_duration(deadline > now ?
                    deadline - now :
                    std::chrono::steady_clock::duration::zero()),
            registry_clients);

        std::vector<hpx::supervision::discovered_peer> peers;
        peers.reserve(registry_clients.size());

        for (hpx::supervision::registry& r : registry_clients)
        {
            // Only include peers whose registry name resolved within the
            // timeout; a locality that never called register_name() (e.g.
            // because it has not run init_supervision() yet) is simply not
            // participating in supervision, not an error.
            if (r.is_ready() && !r.has_exception())
            {
                // The candidate was only ever the starting point to probe; the
                // registry that actually answered is ground truth for the
                // locality, so derive it from the resolved registry client
                peers.push_back(hpx::supervision::discovered_peer{
                    .locality = r.get_locality(),
                    .registry_client = HPX_MOVE(r)});
            }
        }

        return peers;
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
            // exception. A peer that is leaving (hpx::supervision::finalize()
            // started there) refuses the join with
            // hpx::error::service_unavailable; it is dropped like any other
            // peer that couldn't be joined, it is not an error of this call.
            // Either way, once this join() eventually resolves, undo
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
        registry const& local_registry,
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
        // just went away) holds discover_peers() for its whole timeout. Give
        // it only half of the budget, so the peers that did resolve can still
        // be joined. Round the half up so a positive budget never truncates
        // to zero (a zero budget stays zero).
        auto const budget = remaining().value();
        std::vector<discovered_peer> const peers =
            discover_peers(hpx::chrono::steady_duration(
                (budget + std::chrono::steady_clock::duration{1}) / 2));
        std::vector<discovered_peer> joined =
            fan_out_join(local_registry, peers, remaining());

        // fan_out_join()'s success only means join() settled server-side; the
        // registry component's own bookkeeping (marking the entry ready /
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
}    // namespace hpx::supervision

#include <hpx/config/warnings_suffix.hpp>
