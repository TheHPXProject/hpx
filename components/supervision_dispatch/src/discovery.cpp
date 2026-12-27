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
#include <hpx/modules/synchronization.hpp>

#include <hpx/supervision_dispatch/discovery.hpp>
#include <hpx/supervision_dispatch/dispatch_api.hpp>
#include <hpx/supervision_dispatch/registry.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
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

        // Returns the remote localities the given policy selects right now,
        // without this locality and duplicates, in ascending order of their
        // locality ids.
        std::vector<hpx::id_type> select_candidates(
            discovery_policy const& policy)
        {
            std::vector<hpx::id_type> result;
            switch (policy.mode())
            {
            case discovery_mode::all:
                // find_remote_localities() already excludes this locality
                result = hpx::find_remote_localities();
                break;

            case discovery_mode::only:
                result = policy.localities();
                break;

            case discovery_mode::none:
                [[fallthrough]];
            default:
                return result;
            }

            // Sort by locality id, so that the result (and the order of the
            // peers the discovery passes return) doesn't depend on the order
            // of the given localities, and drop duplicates.
            auto const by_locality_id = [](hpx::id_type const& locality) {
                return hpx::naming::get_locality_id_from_id(locality);
            };
            std::ranges::sort(result, {}, by_locality_id);
            auto const duplicates =
                std::ranges::unique(result, {}, by_locality_id);
            result.erase(duplicates.begin(), duplicates.end());

            // Drop this locality (only() may have been given it): a registry
            // joins peers, not itself.
            std::uint32_t const here = hpx::get_locality_id();
            std::erase_if(result, [&](hpx::id_type const& locality) {
                return by_locality_id(locality) == here;
            });
            return result;
        }

        // Whether this locality's supervision state of the given locality
        // latched event::failed: failure detection fenced it, or it reported
        // the failure itself. query_state() only reads the local state, it
        // never talks to the locality in question.
        bool latched_failed(hpx::id_type const& locality)
        {
            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const state = hpx::supervision::query_state(locality, ec);
            return !ec && state.last_event == hpx::supervision::event::failed;
        }

        // Asks (locality 0) once whether the registry name of a locality
        // whose state latched event::failed is registered, without waiting
        // for it to be registered. The future becomes ready with the
        // registry's id if it is, and fails otherwise.
        //
        // The latched state alone doesn't tell whether the locality is lost:
        // this locality may have fenced a peer that is still alive (it was
        // only slow), or one that failed and was initialized again since.
        // Such a peer has its name registered, and a join that creates its
        // entry anew is what clears the latched state here (a join reusing
        // an entry that is still in place leaves it, see registry::join()).
        // A lost locality
        // never registers its name again, and waiting for it would only hold
        // a discovery pass for its full timeout.
        hpx::future<hpx::id_type> check_name(hpx::id_type const& locality)
        {
            hpx::future<hpx::id_type> resolved;
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    resolved = hpx::agas::resolve_name(registry_name(
                        hpx::naming::get_locality_id_from_id(locality)));
                },
                [&](std::exception_ptr const& e) {
                    // the request couldn't even be sent
                    resolved = hpx::make_exceptional_future<hpx::id_type>(e);
                });

            // An unregistered name resolves to an invalid id.
            return resolved.then(
                hpx::launch::sync, [](hpx::future<hpx::id_type>&& f) {
                    hpx::id_type id = f.get();    // rethrows
                    if (!id)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                            "hpx::supervision::check_name",
                            "the locality is known to be lost");
                    }
                    return id;
                });
        }

        // Returns a future that becomes ready with the result of the given
        // lookup or name check if that completed by the deadline, and that
        // fails if it completed only after it.
        //
        // Waiting for a future until the deadline doesn't tell whether it
        // completed in time: wait_until() returns ready for a future that is
        // ready already, however late it became so. When several futures
        // share one deadline, all but the first may be looked at after it,
        // and the caller itself may resume late. The continuation runs on
        // the thread that completes the given future, right after it did (or
        // right away if it is ready already when attached, which the callers
        // do as soon as they have started the lookup), so it records when the
        // result arrived, not when the caller looks at it: a result that
        // arrived in time still counts if the caller resumes late.
        //
        // The clock is read by the continuation, not where the result is
        // produced (for a lookup, in the handling of AGAS's reply), so a
        // thread that is preempted between completing the future and running
        // the continuation, or between starting a lookup and attaching the
        // continuation, makes a result that arrived just before the deadline
        // count as late. Such a result is treated as any late one: its peer
        // isn't reported (and isn't joined, or its join is left again). That
        // is the safe side: a peer missed by one pass is found by the next
        // one, or joins this locality itself, while a peer reported but not
        // joined would be wrong. So the deadline separates timely from late
        // results only up to the scheduling delay of one thread.
        template <typename Future>
        hpx::future<hpx::id_type> completed_by(
            Future&& f, std::chrono::steady_clock::time_point const deadline)
        {
            return f.then(hpx::launch::sync, [deadline](auto&& result) {
                if (std::chrono::steady_clock::now() > deadline)
                {
                    // lightweight: no stack trace etc. for an outcome that
                    // is expected and dropped by the caller
                    std::rethrow_exception(
                        HPX_GET_EXCEPTION(hpx::error::future_wait_timed_out,
                            hpx::throwmode::lightweight,
                            "hpx::supervision::completed_by",
                            "the lookup completed after the deadline"));
                }
                return result.get();    // rethrows
            });
        }

        // The time left from now until deadline, zero once it has passed.
        std::chrono::steady_clock::duration time_left(
            std::chrono::steady_clock::time_point const deadline,
            std::chrono::steady_clock::time_point const now =
                std::chrono::steady_clock::now())
        {
            return now >= deadline ?
                std::chrono::steady_clock::duration::zero() :
                deadline - now;
        }

        // The name check of a candidate this locality knows to be lost (see
        // latched_failed() and check_name()), failing if it answers only
        // after deadline (see completed_by()); an invalid future for any
        // other candidate.
        hpx::future<hpx::id_type> check_name_if_failed(
            hpx::id_type const& candidate,
            std::chrono::steady_clock::time_point const deadline)
        {
            if (!latched_failed(candidate))
            {
                return {};
            }
            return completed_by(check_name(candidate), deadline);
        }

        // Starts the lookups of the registries of all candidates at once,
        // and returns their clients, in the order of the candidates. A
        // candidate this locality knows to be lost (see latched_failed() and
        // check_name()) gets a client that fails unless its name is
        // registered, made from the id the name check resolved, so its name
        // isn't looked up a second time. All other candidates are looked up
        // right away (see find_registry()): no name check, which may take
        // until the deadline of the whole pass, delays their lookups.
        //
        // A lookup that completes only after the given deadline fails (see
        // completed_by()). That is attached to each lookup as it is started,
        // not once all of them are: a lookup that completes in time while
        // the later ones are still being started would be ready already when
        // it was attached, possibly after the deadline, and its timely result
        // would be dropped.
        std::vector<registry> start_lookups(
            std::vector<hpx::id_type> const& candidates,
            std::chrono::steady_clock::time_point const deadline)
        {
            std::vector<registry> lookups;
            lookups.reserve(candidates.size());
            for (hpx::id_type const& candidate : candidates)
            {
                hpx::future<hpx::id_type> name_check =
                    check_name_if_failed(candidate, deadline);
                lookups.emplace_back(name_check.valid() ?
                        HPX_MOVE(name_check) :
                        completed_by(
                            find_registry(candidate).share(), deadline));
            }
            return lookups;
        }

        // Drops the localities this locality knows to be lost (see
        // latched_failed() and check_name()). The name checks are sent all at
        // once, and waited for no longer than the given deadline: a locality
        // whose answer didn't arrive by then is dropped, as it isn't known to
        // be back.
        std::vector<hpx::id_type> drop_known_gone(
            std::vector<hpx::id_type> const& candidates,
            std::chrono::steady_clock::time_point const deadline)
        {
            // the pending name checks, an invalid future where none is needed;
            // a check that answers only after the deadline fails (see
            // completed_by()), as the waits below look at all but the first
            // of them after the deadline
            std::vector<hpx::future<hpx::id_type>> name_checks;
            name_checks.reserve(candidates.size());
            for (hpx::id_type const& candidate : candidates)
            {
                name_checks.push_back(
                    check_name_if_failed(candidate, deadline));
            }

            std::vector<hpx::id_type> result;
            result.reserve(candidates.size());
            for (std::size_t i = 0; i != candidates.size(); ++i)
            {
                hpx::future<hpx::id_type>& check = name_checks[i];
                if (!check.valid() ||
                    (check.wait_until(deadline) == hpx::future_status::ready &&
                        !check.has_exception()))
                {
                    result.push_back(candidates[i]);
                }
            }
            return result;
        }
    }    // namespace

    ////////////////////////////////////////////////////////////////////////////
    discovery_policy discovery_policy::all()
    {
        return discovery_policy(discovery_mode::all);
    }

    discovery_policy discovery_policy::none()
    {
        return discovery_policy(discovery_mode::none);
    }

    discovery_policy discovery_policy::only(
        std::vector<hpx::id_type> localities)
    {
        discovery_policy policy(discovery_mode::only);
        policy.localities_ = HPX_MOVE(localities);
        return policy;
    }

    std::vector<hpx::id_type> discovery_policy::candidates(
        hpx::chrono::steady_duration const& timeout) const
    {
        return drop_known_gone(select_candidates(*this), timeout.from_now());
    }

    ////////////////////////////////////////////////////////////////////////////
    std::vector<hpx::supervision::discovered_peer> discover_peers(
        discovery_policy const& policy,
        hpx::chrono::steady_duration const& timeout)
    {
        // Fire off all registry lookups concurrently, up front, rather than
        // resolving them one locality at a time, the name checks of the
        // localities known to be lost included (see start_lookups()). All
        // names are kept by locality 0 (see registry_name()), so a lookup
        // never waits for a reply from the locality it is about.
        //
        // A lookup that completes only after the deadline fails, so that the
        // readiness checks below, which run once the wait below returned,
        // possibly late, don't collect it (see completed_by()).
        auto const deadline = timeout.from_now();
        std::vector<registry> registry_clients =
            start_lookups(select_candidates(policy), deadline);

        // Bound the whole pass with a single suspend/wake across every
        // candidate, rather than a per-candidate wait_for (which would cost up
        // to registry_clients.size() * timeout in the worst case). Inputs are
        // left untouched by wait_all_for, so they remain individually queryable
        // via is_ready() below regardless of the returned status.
        //
        // The wait ends at the same deadline the lookups were started with
        // (see completed_by()): selecting the candidates and starting the
        // lookups took part of the budget already.
        hpx::wait_all_for_nothrow(
            hpx::chrono::steady_duration(time_left(deadline)),
            registry_clients);

        std::vector<hpx::supervision::discovered_peer> peers;
        peers.reserve(registry_clients.size());

        for (hpx::supervision::registry& r : registry_clients)
        {
            // Only include peers whose registry name resolved within the
            // timeout; a locality that never called register_name() (e.g.
            // because it has not run init_supervision() yet) is simply not
            // participating in supervision, not an error. Neither is one
            // known to be lost (see start_lookups()). One that resolved only
            // after the timeout failed above.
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
                joined_peer const result = f.get();
                discovered_peer joined_peer_entry = peers[i];
                joined_peer_entry.join_epoch = result.join_epoch;
                joined_peer_entry.generation = result.generation;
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
        registry const& local_registry, discovery_policy const& policy,
        hpx::chrono::steady_duration const& timeout)
    {
        // One shared budget for discovery, join, and visibility polling.
        auto const deadline = timeout.from_now();

        // A candidate whose registry never resolves (e.g. a locality that
        // just went away, but isn't known to be lost yet) is given up after
        // half of the budget, so the peers that did resolve can still be
        // joined. Round the half up so a positive budget never truncates to
        // zero (a zero budget stays zero). The budget and the deadline of the
        // lookups come from one reading of the clock, so that the deadline of
        // the lookups never lies past the one of the whole pass.
        auto const now = std::chrono::steady_clock::now();
        auto const budget = time_left(deadline, now);
        auto const lookup_deadline =
            now + (budget + std::chrono::steady_clock::duration{1}) / 2;

        // Start all lookups at once, the name checks of the localities known
        // to be lost included (see start_lookups()); those end at the
        // deadline of the lookups as well. A lookup that completes only after
        // that deadline fails, so its peer isn't joined (see completed_by()).
        std::vector<hpx::id_type> const candidates = select_candidates(policy);
        std::vector<registry> lookups =
            start_lookups(candidates, lookup_deadline);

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
        std::vector<hpx::shared_future<joined_peer>> joins;
        joins.reserve(lookups.size());

        // Whether each join completed by the deadline of the whole pass. As
        // for the lookups, being ready when it is looked at doesn't tell: the
        // collection below may look at a join after the deadline. Attached
        // to each join as it is created, it records when the join completed.
        std::vector<hpx::future<bool>> joined_in_time;
        joined_in_time.reserve(lookups.size());

        for (registry& lookup : lookups)
        {
            // Runs inline once the name resolved, join() only sends the
            // request, it doesn't wait for the reply.
            hpx::shared_future<joined_peer> join = lookup.share().then(
                hpx::launch::sync, [state](hpx::shared_future<hpx::id_type> f) {
                    // the locality of the registry that actually answered,
                    // rethrows if the lookup failed (also if it completed
                    // only after the deadline of the lookups, see
                    // start_lookups())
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
                });

            joined_in_time.push_back(join.then(hpx::launch::sync,
                [deadline](hpx::shared_future<joined_peer> const&) {
                    return std::chrono::steady_clock::now() <= deadline;
                }));
            joins.push_back(HPX_MOVE(join));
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

        // the releases of the joins that completed, but not in time, see below
        std::vector<hpx::future<void>> releases;

        for (std::size_t i = 0; i != joins.size(); ++i)
        {
            hpx::shared_future<joined_peer> const& f = joins[i];

            // A future is marked ready before its continuations run, so the
            // one that records whether the join completed in time may still
            // be about to run (on the thread that completed the join) when
            // the join is seen ready here: wait for it, it doesn't block. If
            // that thread is preempted before the continuation runs, a join
            // that completed just before the deadline counts as late and is
            // left again (see completed_by()).
            if (f.is_ready() && !f.has_exception() && joined_in_time[i].get())
            {
                joined_peer const& result = f.get();
                joined.push_back(discovered_peer{.locality = result.target,
                    .registry_client = HPX_MOVE(lookups[i]),
                    .join_epoch = result.join_epoch,
                    .generation = result.generation});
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

            // Not joined in time, or failed: retract the join, so that
            // registry::snapshot_peers() never lists a peer this call didn't
            // report.
            //
            // A join that completed already (only too late) is released right
            // away, and waited for below, before this call returns: a
            // snapshot taken afterwards doesn't list the peer anymore. A
            // join that failed joined nothing.
            if (f.is_ready())
            {
                if (!f.has_exception())
                {
                    releases.push_back(
                        local_registry.leave(candidates[i], f.get()));
                }
                continue;
            }

            // A join still in progress is retracted once it completes, as
            // fan_out_join() does: waiting for it could take as long as the
            // peer doesn't answer. Until the release has run, a snapshot may
            // list the peer. leave() ignores a join that failed (or that was
            // never started because the name resolved too late).
            local_registry.leave(candidates[i],
                f.then(hpx::launch::sync,
                    [](hpx::shared_future<joined_peer> const& join) {
                        return join.get();    // rethrows
                    }));
        }

        // The releases don't depend on the peers: a leave does its part on
        // this locality first, and doesn't wait for the peer's replies (see
        // server::registry::cleanup_peer()). So this wait is short, also
        // once the budget of the pass is used up.
        hpx::wait_all(releases);

        // A completed join() only means it settled server-side; the registry
        // component's own bookkeeping (marking the entry ready /
        // non-evicting) may not yet be reflected by the very next
        // snapshot_peers() call. snapshot_peers() only ever returns fully
        // joined, non-evicting peers, so a joined locality simply won't
        // appear in the list until that settles. Poll briefly for that
        // visibility before returning, so callers (failure_detection_loop(),
        // find_locality_for()) never observe a "joined" peer the registry
        // snapshot doesn't yet reflect.
        //
        // The polling stays within the budget of the whole pass, the request
        // for a snapshot included: once no time is left, the joins are
        // returned as they are, also if their visibility couldn't be
        // confirmed. There is nothing to confirm if nothing was joined.
        while (!joined.empty())
        {
            hpx::chrono::steady_duration const left(time_left(deadline));
            if (left.value() <= std::chrono::steady_clock::duration::zero())
            {
                break;
            }

            hpx::future<std::vector<server::peer_snapshot>> pending =
                local_registry.snapshot_peers();
            if (pending.wait_for(left) != hpx::future_status::ready)
            {
                break;
            }

            hpx::error_code ec(hpx::throwmode::lightweight);
            auto const snapshot = pending.get(ec);

            bool const all_visible = !ec &&
                std::ranges::all_of(joined, [&](discovered_peer const& peer) {
                    return std::ranges::any_of(
                        snapshot, [&](server::peer_snapshot const& p) {
                            return p.peer_locality == peer.locality &&
                                p.join_epoch == peer.join_epoch;
                        });
                });
            if (all_visible)
            {
                break;
            }

            // retry shortly, but not past the deadline
            hpx::this_thread::sleep_for(
                (std::min) (std::chrono::steady_clock::duration(
                                std::chrono::milliseconds(10)),
                    time_left(deadline)));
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
