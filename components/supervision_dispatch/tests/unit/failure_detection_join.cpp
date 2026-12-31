//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Regression check for the join_epoch seeding fix: failure_detection_loop()'s
// query_failures map must seed a shadow's first tracking entry from its real
// join-time epoch (server::peer_snapshot::join_epoch), not a default-
// constructed 0. Otherwise, a peer that goes silent before the detector's very
// first successful query_state() against it is fenced (if at all) with a stale
// epoch of 0, which publish_event()'s "never regress" contract then silently
// rejects, permanently defeating the fence.
//
// Deliberately isolated from failure_detection.cpp: that file's
// suspend_heartbeat_for_testing() call is documented as one-shot/irreversible
// ("simulating a hard crash"). Reusing its single suspend point here would
// either permanently silence the peer before test_no_false_positives needs it
// live, or (if placed later) no longer exercise the bug, since by then the
// detector has already seeded a real epoch from earlier successful sweeps.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

int probe()
{
    return 1;
}
HPX_PLAIN_ACTION(probe, probe_action);

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
std::atomic<bool> release_pending_calls{false};
std::atomic<int> active_pending_calls{0};

int wait_for_pending_release()
{
    ++active_pending_calls;
    while (!release_pending_calls.load(std::memory_order_acquire))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    --active_pending_calls;
    return 42;
}
HPX_PLAIN_ACTION(wait_for_pending_release, wait_for_pending_release_action);

int count_pending_calls()
{
    return active_pending_calls.load(std::memory_order_acquire);
}
HPX_PLAIN_ACTION(count_pending_calls, count_pending_calls_action);

void release_pending()
{
    release_pending_calls.store(true, std::memory_order_release);
}
HPX_PLAIN_ACTION(release_pending, release_pending_action);

void reset_pending()
{
    release_pending_calls.store(false, std::memory_order_release);
}
HPX_PLAIN_ACTION(reset_pending, reset_pending_action);
#endif

namespace {

    constexpr std::chrono::milliseconds test_poll_timeout{500};

    // Asynchronous eviction, mirroring and fencing all take much longer in a
    // Debug build on a loaded CI machine than they do locally.
    constexpr std::chrono::seconds test_state_deadline{30};

    bool wait_until_fenced(hpx::id_type const& target,
        std::uint64_t const epoch, std::chrono::milliseconds const bound)
    {
        auto const deadline = std::chrono::steady_clock::now() + bound;
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (hpx::supervision::check_admission(target, epoch) ==
                hpx::supervision::dispatch_outcome::rejected_fenced)
            {
                return true;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return hpx::supervision::check_admission(target, epoch) ==
            hpx::supervision::dispatch_outcome::rejected_fenced;
    }
}    // namespace

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
void check_old_call(hpx::future<int>& old_call)
{
    if (old_call.wait_for(test_state_deadline) != hpx::future_status::ready)
    {
        HPX_TEST_MSG(false, "old call remained pending after fencing");
        return;
    }
    bool old_disconnected = false;
    try
    {
        old_call.get();
    }
    catch (hpx::exception const& e)
    {
        old_disconnected =
            e.get_error() == hpx::error::locality_was_disconnected;
    }
    HPX_TEST(old_disconnected);
}

void test_stale_fence_after_shadow_reopens(hpx::id_type const& peer)
{
    auto& manager = hpx::supervision::get_supervision_manager();
    using hpx::supervision::event;
    manager.publish_event(peer, event::started, 0);
    auto const incarnation = hpx::parcelset::detail::locality_epoch_incarnation(
        hpx::naming::get_locality_id_from_id(peer));
    manager.remove_target(peer);
    auto observer = hpx::supervision::register_observer(hpx::launch::sync,
        hpx::find_here(), peer, [](auto const&) { return true; });
    manager.publish_event(peer, event::started, 0);

    hpx::error_code ec;
    auto const stale = manager.publish_event_tracked(
        peer, event::failed, 0, ec, true, incarnation);
    HPX_TEST(!ec);
    HPX_TEST(stale.result == hpx::supervision::publish_result::stale_epoch);
    HPX_TEST(stale.stale_incarnation);
    HPX_TEST(manager.query_state(peer).last_event == event::started);

    // A delayed probe of an earlier epoch in the current incarnation must
    // leave its calls alone.
    manager.publish_event(peer, event::started, 1);
    auto const current = hpx::parcelset::detail::locality_epoch_incarnation(
        hpx::naming::get_locality_id_from_id(peer));
    auto const earlier_epoch = manager.publish_event_tracked(
        peer, event::failed, 0, ec, true, current);
    HPX_TEST(!ec);
    HPX_TEST(
        earlier_epoch.result == hpx::supervision::publish_result::stale_epoch);
    HPX_TEST(!earlier_epoch.stale_incarnation);
    HPX_TEST_EQ(manager.query_state(peer).epoch, 1u);
    hpx::supervision::unregister_observer(
        hpx::launch::sync, hpx::find_here(), observer);
    manager.remove_target(peer);
}

void test_calls_survive_in_place_lifecycle_recovery(
    hpx::id_type const& peer_locality)
{
    hpx::supervision::registry const r(hpx::find_here());
    hpx::supervision::joined_peer const peer =
        r.join(hpx::launch::sync, peer_locality);
    std::uint64_t const old_epoch = peer.join_epoch + 1;
    hpx::supervision::publish_event(hpx::launch::sync, peer_locality,
        peer_locality, hpx::supervision::event::started, old_epoch);

    hpx::future<int> old_call =
        hpx::async<wait_for_pending_release_action>(peer_locality);
    auto const pending_deadline =
        std::chrono::steady_clock::now() + test_state_deadline;
    while (hpx::async<count_pending_calls_action>(peer_locality).get() < 1 &&
        std::chrono::steady_clock::now() < pending_deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST(hpx::async<count_pending_calls_action>(peer_locality).get() >= 1);

    std::uint32_t const peer_id =
        hpx::naming::get_locality_id_from_id(peer_locality);

    // Keep the same registry entry and observer. A new lifecycle arrives
    // without another registry::join, so the observer must advance the call
    // epoch before new work is admitted.
    std::uint64_t const new_epoch = old_epoch + 1;
    hpx::supervision::publish_event(hpx::launch::sync, peer_locality,
        peer_locality, hpx::supervision::event::started, new_epoch);
    auto const mirror_deadline =
        std::chrono::steady_clock::now() + test_state_deadline;
    while (hpx::supervision::query_state(peer_locality).epoch < new_epoch &&
        std::chrono::steady_clock::now() < mirror_deadline)
    {
        hpx::this_thread::yield();
    }
    HPX_TEST_EQ(hpx::supervision::query_state(peer_locality).epoch, new_epoch);

    hpx::future<int> new_call =
        hpx::async<wait_for_pending_release_action>(peer_locality);
    auto const new_pending_deadline =
        std::chrono::steady_clock::now() + test_state_deadline;
    while (hpx::async<count_pending_calls_action>(peer_locality).get() < 2 &&
        std::chrono::steady_clock::now() < new_pending_deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST(hpx::async<count_pending_calls_action>(peer_locality).get() >= 2);
    HPX_TEST(!hpx::parcelset::detail::locality_lost(peer_id, old_epoch));

    check_old_call(old_call);
    hpx::async<release_pending_action>(peer_locality).get();
    HPX_TEST_EQ(new_call.get(), 42);
    auto const completion_deadline =
        std::chrono::steady_clock::now() + test_state_deadline;
    while (hpx::async<count_pending_calls_action>(peer_locality).get() != 0 &&
        std::chrono::steady_clock::now() < completion_deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    HPX_TEST_EQ(hpx::async<count_pending_calls_action>(peer_locality).get(), 0);
    hpx::async<reset_pending_action>(peer_locality).get();
}
#endif

// Regression check for register_observers()'s epoch-sensitive guard (see
// registry_server.cpp's "notification.epoch > join_epoch" handling): a fix that
// only re-arms mirroring for a peer's *first* epoch (e.g. by relying on some
// one-time registration/reset state that is never re-armed on epoch rollover)
// could still silently stop mirroring once the peer rejoins under a new epoch.
// This drives peer_locality through two distinct epochs against the same
// registry and asserts that mirroring - and the "never regress" / stale-epoch
// rejection contract of publish_event() - keeps working identically in the
// second epoch, not just the first.
//
// Reuses the same join()/publish_event() scaffolding as
// test_cross_locality_authoritative_fence() above. In particular,
// peer_locality's locally tracked shadow state carries over from whatever the
// previously run tests in this file left behind, so every epoch used below is
// read back from join()'s return value (peer1.join_epoch / peer2.join_epoch)
// rather than hardcoded - see that test's comment for why.
// Returns the rejoined peer, or nothing if the rejoin never produced a new
// epoch. In that case the fencing test below has nothing valid to work with.
std::optional<hpx::supervision::joined_peer>
test_mirroring_survives_epoch_rollover(hpx::id_type const& peer_locality)
{
    hpx::supervision::registry const r(hpx::find_here());

    // --- Epoch N ---
    hpx::supervision::joined_peer const peer1 =
        r.join(hpx::launch::sync, peer_locality);
    HPX_TEST_NEQ(peer1.target, hpx::invalid_id);

    // start with a new epoch as the previous test leaves the locality in a
    // terminated state
    std::uint64_t const epoch_n = peer1.join_epoch + 1;

    // Drive started -> running -> running under epoch N, confirming mirroring
    // (mirrored epoch matches, event_sequence_number strictly advancing) - the
    // same monotonicity check used by
    // test_cross_locality_sequence_number_increasing() in
    // registry_mirroring.cpp.
    std::vector<hpx::supervision::event> const first_sequence{
        hpx::supervision::event::started, hpx::supervision::event::running,
        hpx::supervision::event::running};

    std::uint64_t previous = 0;
    for (auto const ev : first_sequence)
    {
        hpx::supervision::publish_event(
            hpx::launch::sync, peer_locality, peer_locality, ev, epoch_n);

        auto const deadline =
            std::chrono::steady_clock::now() + test_state_deadline;
        hpx::supervision::lifecycle_state state =
            hpx::supervision::query_state(peer1.target);
        while (state.event_sequence_number <= previous &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::yield();
            state = hpx::supervision::query_state(peer1.target);
        }

        HPX_TEST(state.event_sequence_number > previous);
        HPX_TEST_EQ(state.epoch, epoch_n);
        HPX_TEST(state.last_event == ev);

        previous = state.event_sequence_number;
    }

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    // Keep a call from this peer incarnation pending while it is evicted and
    // joins again. The earlier fence must not abandon a call to the new entry.
    hpx::future<int> old_call =
        hpx::async<wait_for_pending_release_action>(peer_locality);
    std::uint32_t const peer_id =
        hpx::naming::get_locality_id_from_id(peer_locality);

#endif

    // Drive the peer to a terminal event so the registry's own lifecycle
    // observer (registered by the join() above) evicts this entry from its
    // internal peers_ map (see registry::evict_peer() in registry_server.cpp) -
    // the same mechanism test_registry_join_terminal_peer_evicted_from_peers()
    // in registry_join.cpp relies on to make a *later* join() for the same peer
    // mint a fresh epoch instead of returning this same, now-terminal entry.
    hpx::supervision::publish_event(hpx::launch::sync, peer_locality,
        peer_locality, hpx::supervision::event::failed, epoch_n);

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    // Failure detection records the loss as well as publishing failed.
    // The live peer must answer the join while ordinary calls remain fenced.
    HPX_TEST(hpx::parcelset::detail::locality_lost(peer_id, epoch_n));
#endif

    // Eviction is dispatched asynchronously (via hpx::post(), see
    // register_observers()); poll re-joining via the very same registry `r`
    // until it returns a fresh entry. Comparing against peer1 is not enough:
    // the registry's observer has already moved the old entry's join_epoch
    // forward to epoch_n, so until the eviction has run join() hands back
    // that old entry, which differs from peer1 but still has epoch_n.
    hpx::supervision::joined_peer peer2 = peer1;
    auto const rejoin_deadline =
        std::chrono::steady_clock::now() + test_state_deadline;
    while (std::chrono::steady_clock::now() < rejoin_deadline)
    {
        peer2 = r.join(hpx::launch::sync, peer_locality);
        if (peer2.join_epoch > epoch_n)
        {
            break;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    HPX_TEST(peer2 != peer1);
    HPX_TEST_NEQ(peer2.target, hpx::invalid_id);

    std::uint64_t const epoch_n1 = peer2.join_epoch;
    HPX_TEST(epoch_n1 > epoch_n);
    if (epoch_n1 <= epoch_n)
    {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        hpx::future<void> release;
        {
            hpx::parcelset::detail::scoped_peer_probe probe(peer_id);
            release = hpx::async<release_pending_action>(peer_locality);
        }
        release.get();
        HPX_TEST(old_call.wait_for(test_state_deadline) ==
            hpx::future_status::ready);
#endif
        // The rejoin never minted a fresh epoch. Publishing the second
        // sequence under the stale one would wait for state that can no
        // longer arrive, so stop here and let the caller skip the fencing
        // test too, leaving the single failure above.
        return std::nullopt;
    }

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    hpx::future<int> new_call =
        hpx::async<wait_for_pending_release_action>(peer_locality);
    HPX_TEST(!hpx::parcelset::detail::locality_lost(peer_id, epoch_n));
    check_old_call(old_call);
    hpx::async<release_pending_action>(peer_locality).get();
    HPX_TEST_EQ(new_call.get(), 42);
#endif

    // --- Simulated rejoin: epoch N+1 ---
    //
    // Same started -> running -> running -> completed sequence and monotonicity
    // checks as epoch N above, but the mirrored epoch must now track epoch_n1,
    // not remain stuck at epoch_n - exactly the gap a fix that only re-arms
    // mirroring once (for the peer's first epoch) would fail to close.
    std::vector<hpx::supervision::event> const second_sequence{
        hpx::supervision::event::started,
        hpx::supervision::event::running,
        hpx::supervision::event::running,
        hpx::supervision::event::completed,
    };

    previous = 0;
    for (auto const ev : second_sequence)
    {
        hpx::supervision::publish_event(
            hpx::launch::sync, peer_locality, peer_locality, ev, epoch_n1);

        auto const deadline =
            std::chrono::steady_clock::now() + test_state_deadline;
        hpx::supervision::lifecycle_state state =
            hpx::supervision::query_state(peer2.target);

        while (state.event_sequence_number <= previous &&
            std::chrono::steady_clock::now() < deadline)
        {
            hpx::this_thread::yield();
            state = hpx::supervision::query_state(peer2.target);
        }

        HPX_TEST_EQ(state.epoch, epoch_n1);
        HPX_TEST(state.last_event == ev);
        HPX_TEST(state.event_sequence_number > previous);

        previous = state.event_sequence_number;
    }

    // A stale-epoch (N) publish attempted after the rejoin must be rejected the
    // same way as before the rejoin - no leakage into the N+1 state.
    hpx::supervision::lifecycle_state const before_stale =
        hpx::supervision::query_state(
            hpx::launch::sync, peer_locality, peer2.target);

    hpx::supervision::publish_event(hpx::launch::sync, peer_locality,
        peer_locality, hpx::supervision::event::running, epoch_n);

    hpx::supervision::lifecycle_state const after_stale =
        hpx::supervision::query_state(
            hpx::launch::sync, peer_locality, peer2.target);

    HPX_TEST_EQ(after_stale.epoch, before_stale.epoch);
    HPX_TEST_EQ(
        after_stale.event_sequence_number, before_stale.event_sequence_number);
    HPX_TEST(after_stale.last_event == before_stale.last_event);

    return peer2;
}

// The peer suspends its heartbeat immediately after the second barrier
// completes, before the observer's failure_detection_loop() has any realistic
// chance to run a single successful query_state() sweep against it - the exact
// window the old default-0 query_failures seeding mishandled.
void test_fencing_without_prior_successful_query(
    hpx::id_type const& peer_locality,
    hpx::supervision::joined_peer const& peer)
{
    std::uint64_t const join_epoch = peer.join_epoch;
    HPX_TEST_NEQ(join_epoch, static_cast<std::uint64_t>(0));

    auto const state = hpx::supervision::query_state(
        hpx::launch::sync, peer_locality, peer_locality);
    HPX_TEST_EQ(state.epoch, join_epoch);
    HPX_TEST(state.last_event == hpx::supervision::event::completed);

    // the peer's state should have been mirrored here
    auto const local_state = hpx::supervision::query_state(peer_locality);
    HPX_TEST_EQ(local_state.epoch, join_epoch);
    HPX_TEST(local_state.last_event == hpx::supervision::event::completed);

    bool const fenced =
        wait_until_fenced(peer_locality, join_epoch, test_state_deadline);
    HPX_TEST(fenced);

    HPX_TEST(hpx::supervision::check_admission(peer_locality, join_epoch) ==
        hpx::supervision::dispatch_outcome::rejected_fenced);

    hpx::future<int> f = hpx::supervision::dispatch_work<probe_action>(
        peer_locality, join_epoch);

    // A fenced target has to fail fast. Waiting on the future without a bound
    // leaves this locality stuck and the peer waiting at the final barrier,
    // which turns a missed fence into a test timeout instead of a failure.
    if (f.wait_for(test_state_deadline) != hpx::future_status::ready)
    {
        HPX_TEST_MSG(false, "dispatch to a fenced target did not complete");
        return;
    }

    bool caught = false;
    try
    {
        f.get();
        HPX_TEST(false);
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST(hpx::get_error(e) == hpx::error::target_fenced);
    }
    HPX_TEST(caught);
}

int hpx_main()
{
    std::vector<hpx::id_type> const remote_localities =
        hpx::find_remote_localities();
    HPX_TEST(!remote_localities.empty());
    if (remote_localities.empty())
    {
        return hpx::finalize();
    }

    hpx::id_type const& peer_locality = remote_localities.front();
    bool const is_observer = (hpx::get_locality_id() == 0);

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);

    HPX_TEST_NO_THROW(hpx::supervision::init(hpx::launch::sync));
    hpx::distributed::barrier::synchronize();

    // Peer suspends heartbeat immediately after join, before any barrier-
    // synchronized step could let the observer succeed even once. No
    // no-false-positives case to preserve in this file, unlike
    // failure_detection.cpp.
    if (!is_observer)
    {
        hpx::supervision::testing::suspend_heartbeat_for_testing();
    }
    hpx::distributed::barrier::synchronize();

    if (is_observer)
    {
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        test_stale_fence_after_shadow_reopens(peer_locality);
        test_calls_survive_in_place_lifecycle_recovery(peer_locality);
#endif
        std::optional<hpx::supervision::joined_peer> const peer =
            test_mirroring_survives_epoch_rollover(peer_locality);
        if (peer)
        {
            test_fencing_without_prior_successful_query(peer_locality, *peer);
        }
    }

    hpx::distributed::barrier::synchronize();
    hpx::supervision::finalize();

    return hpx::finalize();
}

int main(int const argc, char* argv[])
{
    int const result = hpx::init(argc, argv);

    // non-console localities may see the runtime being shutdown before they
    // call finalize, causing an error to be reported that can be ignored.
    HPX_TEST(result == 0 || result == -1);

    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
