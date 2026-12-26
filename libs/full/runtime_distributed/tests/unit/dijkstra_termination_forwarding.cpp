//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Unit tests for the ring-walk fallback logic used while forwarding the
// Dijkstra termination detection token (see
// hpx::components::server::detail::dijkstra_make_ring and
// hpx::components::server::detail::dijkstra_forward_token), and for the
// time limits and color rules around it. These tests
// exercise the pure decision logic through a mocked send callback, without
// requiring AGAS, parcels, or a running distributed runtime.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <system_error>
#include <utility>
#include <vector>

using hpx::components::server::detail::dijkstra_clamp_send_timeout;
using hpx::components::server::detail::dijkstra_color_after_failed_send;
using hpx::components::server::detail::dijkstra_count_send_timeouts;
using hpx::components::server::detail::dijkstra_count_undeliverable_probe;
using hpx::components::server::detail::dijkstra_destination_gone;
using hpx::components::server::detail::dijkstra_extended_return_timeout;
using hpx::components::server::detail::dijkstra_extended_send_timeout;
using hpx::components::server::detail::dijkstra_forward_token;
using hpx::components::server::detail::dijkstra_initial_send_timeout;
using hpx::components::server::detail::dijkstra_make_ring;
using hpx::components::server::detail::dijkstra_max_return_timeout_doublings;
using hpx::components::server::detail::dijkstra_max_send_timeout_ms;
using hpx::components::server::detail::dijkstra_min_send_timeout_ms;
using hpx::components::server::detail::dijkstra_return_timeout;
using hpx::components::server::detail::dijkstra_send_timeout_count;
using hpx::components::server::detail::dijkstra_send_timeout_reset_probes;
using hpx::components::server::detail::dijkstra_should_reprobe;
using hpx::components::server::detail::dijkstra_valid_send_timeout;

namespace {

    // Records every locality id that the mocked send was invoked with, in
    // call order, and returns a caller-supplied result for each target.
    struct mock_send
    {
        explicit mock_send(std::vector<std::uint32_t> live_targets)
          : live_targets_(HPX_MOVE(live_targets))
        {
        }

        bool operator()(std::uint32_t const target_locality_id)
        {
            calls_.push_back(target_locality_id);
            for (auto const live : live_targets_)
            {
                if (live == target_locality_id)
                {
                    succeeded_calls_.push_back(target_locality_id);
                    return true;
                }
            }
            return false;
        }

        std::vector<std::uint32_t> live_targets_;
        std::vector<std::uint32_t> calls_;
        std::vector<std::uint32_t> succeeded_calls_;
    };
}    // namespace

// The ring of five localities without gaps, as the initiator builds it.
std::vector<std::uint32_t> const full_ring{4, 3, 2, 1, 0};

// 1. Happy path -- immediate neighbor alive.
void test_immediate_neighbor_alive()
{
    mock_send send({3});
    auto const result = dijkstra_forward_token(full_ring, 4, 0, send);

    HPX_TEST(result == std::optional<std::uint32_t>(3));
    std::vector<std::uint32_t> const expected_calls{3};
    HPX_TEST(send.calls_ == expected_calls);
}

// 2. One dead intermediate locality -- the walk should skip it rather than
//    looping forever or stopping early.
void test_one_dead_intermediate_locality()
{
    mock_send send({2});
    auto const result = dijkstra_forward_token(full_ring, 4, 0, send);

    HPX_TEST(result == std::optional<std::uint32_t>(2));
    std::vector<std::uint32_t> const expected_calls{3, 2};
    HPX_TEST(send.calls_ == expected_calls);
}

// 3. All intermediates dead -- the walk ends with the initiator, its last
//    candidate, and reports that no send succeeded if that one fails too. In
//    production the send to the initiator only fails if it is another
//    locality; see test 9 for the initiator forwarding the token itself.
void test_all_intermediates_dead_reaches_initiator()
{
    mock_send send({});
    auto const result = dijkstra_forward_token(full_ring, 4, 0, send);

    HPX_TEST(!result);
    std::vector<std::uint32_t> const expected_calls{3, 2, 1, 0};
    HPX_TEST(send.calls_ == expected_calls);
    HPX_TEST(send.succeeded_calls_.empty());
}

// 4. Fallback target itself unreachable -- the walk truthfully reports that
//    nobody along the ring accepted the token, and
//    runtime_support::dijkstra_termination then retries the direct send to the
//    initiator max_fallback_attempts times before logging that the initiator
//    will never see this token. Model that retry so the attempt count stays
//    pinned to the production one.
void test_fallback_to_initiator_also_unreachable()
{
    constexpr int max_fallback_attempts = 3;
    constexpr std::uint32_t initiating_locality_id = 0;

    mock_send send({});
    HPX_TEST(
        !dijkstra_forward_token(full_ring, 4, initiating_locality_id, send));

    // the fallback send to the initiator fails on every attempt
    mock_send fallback_send({});
    bool fallback_sent = false;
    for (int attempt = 0; !fallback_sent && attempt != max_fallback_attempts;
        ++attempt)
    {
        fallback_sent = fallback_send(initiating_locality_id);
    }

    HPX_TEST(!fallback_sent);
    HPX_TEST_EQ(fallback_send.calls_.size(),
        static_cast<std::size_t>(max_fallback_attempts));
    for (std::uint32_t const call : fallback_send.calls_)
    {
        HPX_TEST_EQ(call, initiating_locality_id);
    }
}

// 5. Wrap-around -- the token at the last entry of the ring goes on to the
//    first one, i.e. the initiator 0 starts a probe at the highest id.
void test_wrap_around()
{
    mock_send send({4});
    auto const result = dijkstra_forward_token(full_ring, 0, 0, send);

    HPX_TEST(result == std::optional<std::uint32_t>(4));
    std::vector<std::uint32_t> const expected_calls{4};
    HPX_TEST(send.calls_ == expected_calls);

    // An initiator in the middle of the ring: the token at 0 wraps around to
    // 4 and travels on down to the initiator.
    mock_send middle({});
    HPX_TEST(!dijkstra_forward_token(full_ring, 0, 2, middle));
    std::vector<std::uint32_t> const expected_middle{4, 3, 2};
    HPX_TEST(middle.calls_ == expected_middle);
}

// 6. Gaps -- the ring holds the ids of the localities that exist, whatever
//    their values, so localities above the number of localities (one that
//    connected later) are asked, and ids of localities that have gone away
//    are never tried.
void test_ring_with_gaps()
{
    std::vector<std::uint32_t> const ring = dijkstra_make_ring({0, 7, 3, 7});
    std::vector<std::uint32_t> const expected_ring{7, 3, 0};
    HPX_TEST(ring == expected_ring);

    // a probe started by 0 is handed to 7 first
    mock_send send({7});
    HPX_TEST(dijkstra_forward_token(ring, 0, 0, send) ==
        std::optional<std::uint32_t>(7));

    // 7 skips the ids 6 to 4, which are not part of the ring
    mock_send from_7({});
    HPX_TEST(!dijkstra_forward_token(ring, 7, 0, from_7));
    std::vector<std::uint32_t> const expected_calls{3, 0};
    HPX_TEST(from_7.calls_ == expected_calls);
}

// 7. A token for a ring this locality is not part of (a stale token of an
//    earlier probe, for instance) is not forwarded at all; the initiator never
//    forwards to itself unless no other locality accepted the token.
void test_not_part_of_ring()
{
    mock_send send({0, 1, 2, 3, 4});
    HPX_TEST(!dijkstra_forward_token(full_ring, 5, 0, send));
    HPX_TEST(send.calls_.empty());

    // a ring with only the initiator: no other locality to hand the token to
    mock_send alone({0});
    HPX_TEST(
        !dijkstra_forward_token(std::vector<std::uint32_t>{0}, 0, 0, alone));
    HPX_TEST(alone.calls_.empty());
}

// 8. Regression for the unbounded retry when the token cannot be handed to any
//    locality (dijkstra_termination_detection). An undeliverable probe marks
//    the initiator black again, so before this bound the retry loop reprobed
//    forever and shutdown burned the whole job wall clock instead of failing
//    with a diagnostic. dijkstra_should_reprobe is the loop's real exit
//    condition, so these cases pin it directly.
void test_undeliverable_probes_are_bounded()
{
    constexpr std::size_t max_probes = 3;

    // A white initiator terminates regardless of the count.
    HPX_TEST(!dijkstra_should_reprobe(false, 0, max_probes));
    HPX_TEST(!dijkstra_should_reprobe(false, max_probes, max_probes));

    // A black initiator keeps probing while probes are still being delivered.
    HPX_TEST(dijkstra_should_reprobe(true, 0, max_probes));
    HPX_TEST(dijkstra_should_reprobe(true, max_probes - 1, max_probes));

    // Once the bound is reached the loop stops even though the initiator is
    // still black. This is the case that used to spin forever.
    HPX_TEST(!dijkstra_should_reprobe(true, max_probes, max_probes));

    // Rule 3 repetition stays unbounded: an undeliverable count that never
    // grows keeps reprobing however many probes have run.
    for (std::size_t probe = 0; probe != 100; ++probe)
    {
        HPX_TEST(dijkstra_should_reprobe(true, 0, max_probes));
    }
}

// 9. The loop drives that predicate off a real ring walk. The initiator is the
//    walk's own last candidate, and when the initiator forwards the token, that
//    send is local and always succeeds. A broken ring therefore still reports
//    a successful handoff, so the bound has to count probes that reached no
//    other locality rather than probes that failed to send. The bound then
//    only has to fire for a busy initiator, since a passive one settles
//    termination on the first probe: if nothing else is reachable, nothing
//    else can still be running. These cases pin that down.
void test_bound_reached_only_when_nothing_is_reachable()
{
    constexpr std::uint32_t initiating_locality_id = 0;
    constexpr std::size_t max_probes = 3;

    // Whether the token comes back black is decided by the local thread
    // manager inside send_dijkstra_termination_token, not by the ring walk, so
    // it is an input here rather than something inferred from reachability.
    auto const run_probes = [&](mock_send& send, bool const initiator_busy) {
        std::size_t undeliverable = 0;
        std::size_t probes = 0;
        bool initiator_black = false;
        do
        {
            // The initiator walks the ring from its own entry, as the retry
            // loop does for every probe.
            auto target = dijkstra_forward_token(full_ring,
                initiating_locality_id, initiating_locality_id, send);

            if (!target && send(initiating_locality_id))
            {
                target = initiating_locality_id;
            }

            // every failed send is to a locality that is gone here
            undeliverable = dijkstra_count_undeliverable_probe(undeliverable,
                target && *target != initiating_locality_id, false);

            initiator_black = initiator_busy;
            ++probes;
        } while (dijkstra_should_reprobe(
            initiator_black, undeliverable, max_probes));

        return probes;
    };

    {
        mock_send send({});    // nothing reachable at all
        HPX_TEST_EQ(run_probes(send, true), max_probes);
        HPX_TEST(send.succeeded_calls_.empty());
        HPX_TEST(!send.calls_.empty());
    }

    {
        // The case that actually happens: the ring is broken, but the walk's
        // last hop and the fallback both target the initiator, whose own send
        // is local and cannot fail. Every probe reports a successful handoff
        // and must still count as undeliverable, or a busy initiator reprobes
        // forever.
        mock_send send({initiating_locality_id});
        HPX_TEST_EQ(run_probes(send, true), max_probes);
        HPX_TEST(!send.succeeded_calls_.empty());
        for (std::uint32_t const call : send.succeeded_calls_)
        {
            HPX_TEST_EQ(call, initiating_locality_id);
        }
    }

    {
        // Same broken ring, but this locality has gone passive. Nothing else
        // is reachable, so nothing else can still be running, and the white
        // token settles termination on the first probe. The bound is not
        // needed here and must not delay shutdown.
        mock_send send({initiating_locality_id});
        HPX_TEST_EQ(run_probes(send, false), static_cast<std::size_t>(1));
    }

    {
        mock_send send({4});    // intact ring
        HPX_TEST_EQ(run_probes(send, false), static_cast<std::size_t>(1));
        std::vector<std::uint32_t> const expected = {4};
        HPX_TEST(send.succeeded_calls_ == expected);
    }
}
// 10. hpx.termination_detection.send_timeout is parsed as a signed number and
//     checked against these limits. A negative value (which an unsigned parse
//     used to turn into a huge one, and that into a negative duration), zero
//     (also what a value that doesn't parse yields) and values beyond the
//     limit are rejected.
void test_send_timeout_limits()
{
    HPX_TEST(!dijkstra_valid_send_timeout(-1));
    HPX_TEST(!dijkstra_valid_send_timeout(0));
    HPX_TEST(!dijkstra_valid_send_timeout(
        (std::numeric_limits<std::int64_t>::min)()));
    HPX_TEST(!dijkstra_valid_send_timeout(
        (std::numeric_limits<std::int64_t>::max)()));
    HPX_TEST(!dijkstra_valid_send_timeout(dijkstra_max_send_timeout_ms + 1));

    HPX_TEST(dijkstra_valid_send_timeout(dijkstra_min_send_timeout_ms));
    HPX_TEST(dijkstra_valid_send_timeout(10000));
    HPX_TEST(dijkstra_valid_send_timeout(dijkstra_max_send_timeout_ms));

    // The largest accepted value is a valid duration in nanoseconds.
    HPX_TEST(std::chrono::milliseconds(dijkstra_max_send_timeout_ms) <
        std::chrono::duration_cast<std::chrono::milliseconds>(
            (std::chrono::nanoseconds::max) ()));
}

// 11. A failed send restores the color the locality had before it whitened
//     itself for the send. A send that failed for any reason other than the
//     destination being gone, or that timed out, also makes it black: the
//     destination may be alive and busy, and the probe must not succeed
//     without it. A destination that is gone can't do any work anymore, and
//     skipping it keeps the color.
void test_color_after_failed_send()
{
    HPX_TEST(!dijkstra_color_after_failed_send(false, true));
    HPX_TEST(dijkstra_color_after_failed_send(true, true));
    HPX_TEST(dijkstra_color_after_failed_send(false, false));
    HPX_TEST(dijkstra_color_after_failed_send(true, false));
}

// 12. A probe that skips a locality because the send to it failed (or timed
//     out) comes back black, so the initiator probes again, while a probe
//     that skips a locality that is gone may still succeed. This replays the
//     ring walk of every locality with the color rule above. Locality 3 is
//     the one the sends fail for.
void test_timed_out_send_makes_the_probe_unsuccessful()
{
    constexpr std::uint32_t initiating_locality_id = 0;

    auto const run_probe = [&](bool const destination_gone) {
        bool token_black = false;    // the initiator sends a white token
        std::uint32_t at = initiating_locality_id;
        do
        {
            // Every locality is passive and white, a failed send changes
            // the color of the locality the token is at, and with that the
            // token it hands on next.
            bool black = false;
            auto const target = dijkstra_forward_token(full_ring, at,
                initiating_locality_id, [&](std::uint32_t const to) {
                    if (to == 3)
                    {
                        black = dijkstra_color_after_failed_send(
                            black, destination_gone);
                        return false;
                    }
                    token_black = token_black || black;
                    black = false;    // rule 5: whiten when handing over
                    return true;
                });
            HPX_TEST(target.has_value());
            if (!target)
            {
                break;
            }
            at = *target;
        } while (at != initiating_locality_id);
        return token_black;
    };

    HPX_TEST(run_probe(false));    // failed or timed out: unsuccessful
    HPX_TEST(!run_probe(true));    // gone: the probe may succeed

    // The initiator alone: nothing to skip, the probe succeeds.
    std::vector<std::uint32_t> const alone{initiating_locality_id};
    mock_send send({initiating_locality_id});
    HPX_TEST(!dijkstra_forward_token(
        alone, initiating_locality_id, initiating_locality_id, send));
    HPX_TEST(send.calls_.empty());
}

// 13. The initiator waits for its token for one forwarding step per locality
//     in the ring, and the wait saturates instead of overflowing.
void test_return_timeout()
{
    using std::chrono::milliseconds;
    constexpr milliseconds passivity(10);

    HPX_TEST(dijkstra_return_timeout(5, milliseconds(10000), passivity) ==
        milliseconds(5 * 10010));
    HPX_TEST(dijkstra_return_timeout(2, milliseconds(1), passivity) ==
        milliseconds(2 * 11));

    // A ring holds the initiator at least.
    HPX_TEST(dijkstra_return_timeout(0, milliseconds(100), passivity) ==
        milliseconds(110));

    // Huge rings and the largest send timeout saturate at one year.
    milliseconds const max_timeout = std::chrono::hours(24 * 365);
    HPX_TEST(dijkstra_return_timeout((std::numeric_limits<std::size_t>::max)(),
                 milliseconds(dijkstra_max_send_timeout_ms),
                 passivity) == max_timeout);
    HPX_TEST(dijkstra_return_timeout(1000,
                 milliseconds(dijkstra_max_send_timeout_ms),
                 passivity) == max_timeout);
    HPX_TEST(
        dijkstra_return_timeout(10, milliseconds(dijkstra_max_send_timeout_ms),
            passivity) < max_timeout);

    // A step that is not positive (an invalid input) doesn't divide by zero.
    HPX_TEST(dijkstra_return_timeout(3, milliseconds(0), milliseconds(0)) ==
        max_timeout);
}

// 13a. After probes whose tokens didn't come back in time, the initiator waits
//      longer: the limit doubles per such probe in a row, up to a bound, and
//      saturates instead of overflowing.
void test_extended_return_timeout()
{
    using std::chrono::milliseconds;
    constexpr milliseconds base(22);

    HPX_TEST(dijkstra_extended_return_timeout(base, 0) == base);
    HPX_TEST(dijkstra_extended_return_timeout(base, 1) == 2 * base);
    HPX_TEST(dijkstra_extended_return_timeout(base, 3) == 8 * base);

    // the doubling stops at the bound
    milliseconds const longest =
        base * (1 << dijkstra_max_return_timeout_doublings);
    HPX_TEST(dijkstra_extended_return_timeout(
                 base, dijkstra_max_return_timeout_doublings) == longest);
    HPX_TEST(dijkstra_extended_return_timeout(
                 base, dijkstra_max_return_timeout_doublings + 1) == longest);
    HPX_TEST(dijkstra_extended_return_timeout(
                 base, (std::numeric_limits<std::size_t>::max)()) == longest);

    // saturates at one year
    milliseconds const max_timeout = std::chrono::hours(24 * 365);
    HPX_TEST(dijkstra_extended_return_timeout(max_timeout, 1) == max_timeout);
    HPX_TEST(
        dijkstra_extended_return_timeout(max_timeout / 3, 2) == max_timeout);
}

// 13b. Without hpx.termination_detection.send_timeout, the send limit starts
//      at hpx.agas.rpc_timeout / 16, kept within the accepted range of send
//      limits.
void test_initial_send_timeout()
{
    using std::chrono::milliseconds;

    // the default RPC timeout (60 s) gives 3.75 s
    HPX_TEST(dijkstra_initial_send_timeout(milliseconds(60000)) ==
        milliseconds(3750));
    HPX_TEST(
        dijkstra_initial_send_timeout(milliseconds(1600)) == milliseconds(100));

    // a very short RPC timeout doesn't lead to a limit below 1 ms, a very
    // long one not to a limit beyond the largest accepted one
    HPX_TEST(dijkstra_initial_send_timeout(milliseconds(0)) ==
        milliseconds(dijkstra_min_send_timeout_ms));
    HPX_TEST(dijkstra_initial_send_timeout(milliseconds(15)) ==
        milliseconds(dijkstra_min_send_timeout_ms));
    HPX_TEST(dijkstra_initial_send_timeout((milliseconds::max) ()) ==
        milliseconds(dijkstra_max_send_timeout_ms));

    // the cap (the RPC timeout itself) is kept within the same range
    HPX_TEST(dijkstra_clamp_send_timeout(milliseconds(60000)) ==
        milliseconds(60000));
    HPX_TEST(dijkstra_clamp_send_timeout(milliseconds(-5)) ==
        milliseconds(dijkstra_min_send_timeout_ms));
    HPX_TEST(dijkstra_clamp_send_timeout((milliseconds::max) ()) ==
        milliseconds(dijkstra_max_send_timeout_ms));
}

// 13c. The send limit doubles per probe in a row with a timed-out send, up
//      to the cap; no such probe (a reset) gives the starting value; a
//      starting value above the cap is kept; and the doubling doesn't
//      overflow, however close the cap is to the largest duration.
void test_extended_send_timeout()
{
    using std::chrono::milliseconds;
    constexpr milliseconds start(3750);
    constexpr milliseconds cap(60000);

    // reset: no probe with a timed-out send
    HPX_TEST(dijkstra_extended_send_timeout(start, cap, 0) == start);

    // doubling
    HPX_TEST(dijkstra_extended_send_timeout(start, cap, 1) == 2 * start);
    HPX_TEST(dijkstra_extended_send_timeout(start, cap, 2) == 4 * start);
    HPX_TEST(dijkstra_extended_send_timeout(start, cap, 4) == 16 * start);

    // the cap: 3750 * 32 would exceed it
    HPX_TEST(dijkstra_extended_send_timeout(start, cap, 5) == cap);
    HPX_TEST(dijkstra_extended_send_timeout(start, cap, 100) == cap);
    HPX_TEST(dijkstra_extended_send_timeout(
                 start, cap, (std::numeric_limits<std::size_t>::max)()) == cap);

    // a limit that reaches the cap exactly
    HPX_TEST(dijkstra_extended_send_timeout(cap / 4, cap, 2) == cap);
    HPX_TEST(dijkstra_extended_send_timeout(cap / 4, cap, 3) == cap);

    // a starting value at or above the cap is kept, never shrunk
    HPX_TEST(dijkstra_extended_send_timeout(cap, cap, 0) == cap);
    HPX_TEST(dijkstra_extended_send_timeout(cap, cap, 3) == cap);
    HPX_TEST(dijkstra_extended_send_timeout(2 * cap, cap, 0) == 2 * cap);
    HPX_TEST(dijkstra_extended_send_timeout(2 * cap, cap, 7) == 2 * cap);

    // no overflow near the largest representable duration
    constexpr milliseconds huge = (milliseconds::max) ();
    HPX_TEST(
        dijkstra_extended_send_timeout(huge / 3, huge, 1) == 2 * (huge / 3));
    HPX_TEST(dijkstra_extended_send_timeout(huge / 3, huge, 2) == huge);
    HPX_TEST(dijkstra_extended_send_timeout(milliseconds(1), huge,
                 (std::numeric_limits<std::size_t>::max)()) == huge);

    // a start value that can't grow (an invalid input) doesn't loop forever
    HPX_TEST(dijkstra_extended_send_timeout(milliseconds(0), cap, 1000) ==
        milliseconds(0));
}

// 13d. The initiator counts the probes with a timed-out send: each one
//      doubles the send limit once more. The limit goes back to its
//      starting value only after dijkstra_send_timeout_reset_probes probes
//      in a row without one, and a probe whose token didn't come back
//      leaves the count unchanged. Neither number overflows.
void test_count_send_timeouts()
{
    static_assert(dijkstra_send_timeout_reset_probes == 2);

    dijkstra_send_timeout_count count;
    HPX_TEST_EQ(count.timed_out_probes, static_cast<std::size_t>(0));

    // two probes with a timed-out send
    count = dijkstra_count_send_timeouts(count, true, true);
    count = dijkstra_count_send_timeouts(count, true, false);
    HPX_TEST_EQ(count.timed_out_probes, static_cast<std::size_t>(2));

    // the first probe without one keeps the limit
    count = dijkstra_count_send_timeouts(count, false, true);
    HPX_TEST_EQ(count.timed_out_probes, static_cast<std::size_t>(2));
    HPX_TEST_EQ(count.probes_without_timeout, static_cast<std::size_t>(1));

    // a probe whose token didn't come back tells neither way
    count = dijkstra_count_send_timeouts(count, false, false);
    HPX_TEST_EQ(count.timed_out_probes, static_cast<std::size_t>(2));
    HPX_TEST_EQ(count.probes_without_timeout, static_cast<std::size_t>(1));

    // the second one in a row resets it
    count = dijkstra_count_send_timeouts(count, false, true);
    HPX_TEST_EQ(count.timed_out_probes, static_cast<std::size_t>(0));

    // a probe with a timed-out send in between starts the row anew
    count = dijkstra_count_send_timeouts(count, true, true);
    count = dijkstra_count_send_timeouts(count, false, true);
    count = dijkstra_count_send_timeouts(count, true, true);
    count = dijkstra_count_send_timeouts(count, false, true);
    HPX_TEST_EQ(count.timed_out_probes, static_cast<std::size_t>(2));
    count = dijkstra_count_send_timeouts(count, false, true);
    HPX_TEST_EQ(count.timed_out_probes, static_cast<std::size_t>(0));

    // saturation
    constexpr std::size_t max_count = (std::numeric_limits<std::size_t>::max)();
    count = dijkstra_count_send_timeouts({max_count, 0}, true, true);
    HPX_TEST_EQ(count.timed_out_probes, max_count);
    count = dijkstra_count_send_timeouts({max_count, max_count}, false, true);
    HPX_TEST_EQ(count.probes_without_timeout, max_count);
    HPX_TEST_EQ(count.timed_out_probes, static_cast<std::size_t>(0));
}

// 13e. A link that is consistently slower than the starting send limit no
//      longer keeps termination detection from ending. This replays the
//      probes of the initiator over a ring of the initiator and one other
//      locality, whose send back to the initiator takes 30 ms, with a
//      starting limit of 20 ms: a timed-out send makes the other locality
//      black (see dijkstra_color_after_failed_send()), which taints the
//      next probe as well, with or without a report of the reason.
void test_send_limit_grows_until_sends_complete()
{
    using std::chrono::milliseconds;
    constexpr milliseconds start(20);
    constexpr milliseconds cap(60000);

    // Returns the probe that ended termination detection, 0 if none did
    // within the given number of probes. With report_reason false, the
    // other locality doesn't report that its color is due to a timed-out
    // send (as for a lack of passivity caused by the threads still busy
    // with the timed-out send), the initiator learns only of the timeouts
    // of the probe itself.
    auto const run = [&](milliseconds const send_duration,
                         bool const report_reason,
                         std::uint64_t const max_probes) -> std::uint64_t {
        dijkstra_send_timeout_count count;

        // the other locality's color, and whether it is black because of a
        // timed-out send
        bool black = false;
        bool black_timed_out = false;

        for (std::uint64_t probe = 1; probe <= max_probes; ++probe)
        {
            milliseconds const limit = dijkstra_extended_send_timeout(
                start, cap, count.timed_out_probes);

            // the other locality hands on its color (rule 2) and the reason
            // for it, and whitens (rule 5)
            bool token_black = black;
            bool report = report_reason && black_timed_out;
            black = false;
            black_timed_out = false;

            if (send_duration > limit)
            {
                // The send times out, and so do the retries, which leaves
                // the locality black (a copy of the token may still be
                // delivered late, and the initiator learns of the timeout
                // in this probe in any case).
                black = dijkstra_color_after_failed_send(black, false);
                black_timed_out = true;
                token_black = true;
                report = true;
            }

            if (!token_black)
            {
                return probe;
            }
            count = dijkstra_count_send_timeouts(count, report, true);
        }
        return 0;
    };

    // 20 ms times out, 40 ms completes but carries the color of the
    // timed-out send, which keeps the limit, and the next probe with 40 ms
    // (or 80 ms, if the reason was reported) ends termination detection.
    HPX_TEST_EQ(run(milliseconds(30), true, 1000), std::uint64_t(3));
    HPX_TEST_EQ(run(milliseconds(30), false, 1000), std::uint64_t(3));

    // A link slower than half the cap still lets termination detection end,
    // after the limit has reached the cap.
    HPX_TEST(run(milliseconds(50000), false, 1000) != 0);

    // A send that takes longer than the cap times out every time.
    HPX_TEST_EQ(run(milliseconds(70000), true, 1000), std::uint64_t(0));
}

// 14. Probes that reach no other locality count towards the bound only if
//     every locality they skipped is gone. A probe that skipped a locality
//     the send to which failed otherwise, or timed out, leaves the count as
//     it is: the locality is still registered and may be busy, so it must
//     not let termination detection give up and shutdown proceed. Such
//     probes repeat for as long as the locality doesn't take the token.
void test_skipped_live_locality_is_not_undeliverable()
{
    constexpr std::size_t max_probes = 3;

    // reaching another locality ends the sequence, whatever else happened
    HPX_TEST_EQ(dijkstra_count_undeliverable_probe(2, true, false),
        static_cast<std::size_t>(0));
    HPX_TEST_EQ(dijkstra_count_undeliverable_probe(2, true, true),
        static_cast<std::size_t>(0));

    // nothing reached, every other locality is gone: counts
    HPX_TEST_EQ(dijkstra_count_undeliverable_probe(0, false, false),
        static_cast<std::size_t>(1));
    HPX_TEST_EQ(dijkstra_count_undeliverable_probe(2, false, false),
        static_cast<std::size_t>(3));

    // nothing reached, but a live locality was skipped: doesn't count
    HPX_TEST_EQ(dijkstra_count_undeliverable_probe(0, false, true),
        static_cast<std::size_t>(0));
    HPX_TEST_EQ(dijkstra_count_undeliverable_probe(2, false, true),
        static_cast<std::size_t>(2));

    // Replay the initiator's loop: every send to another locality times out
    // (the localities are registered but don't take the token). The probes
    // are unsuccessful, and the bound never ends them.
    constexpr std::uint32_t initiating_locality_id = 0;
    std::size_t undeliverable = 0;
    for (std::size_t probe = 0; probe != 100; ++probe)
    {
        bool initiator_black = false;    // white probe, passive initiator
        bool skipped_live_locality = false;
        auto const send = [&](std::uint32_t const to) {
            if (to == initiating_locality_id)
            {
                return true;    // the local send always succeeds
            }
            // a timed-out send makes the initiator black
            initiator_black =
                dijkstra_color_after_failed_send(initiator_black, false);
            skipped_live_locality = true;
            return false;
        };

        // the initiator's walk ends before its own entry, and the token
        // falls back to the initiator, as in the initiator's loop
        auto target = dijkstra_forward_token(
            full_ring, initiating_locality_id, initiating_locality_id, send);
        if (!target && send(initiating_locality_id))
        {
            target = initiating_locality_id;
        }
        HPX_TEST(target.has_value() && *target == initiating_locality_id);

        undeliverable = dijkstra_count_undeliverable_probe(undeliverable,
            target && *target != initiating_locality_id, skipped_live_locality);

        HPX_TEST(initiator_black);
        HPX_TEST(dijkstra_should_reprobe(
            initiator_black, undeliverable, max_probes));
    }
    HPX_TEST_EQ(undeliverable, static_cast<std::size_t>(0));
}

// 15. A send to a locality that is still registered fails with an error
//     other than a disconnect (a reset connection, a failed connect): the
//     locality isn't taken for gone, the probe ends black, and the next probe
//     asks the locality again. A disconnect counts as gone only if the
//     locality is known to be gone, which is asked only then.
void test_send_error_to_live_locality()
{
    // the error codes the parcel layer may report, in every throw mode
    auto const errors_of = [](hpx::error const e) {
        int const value = static_cast<int>(e);
        return std::vector<std::error_code>{
            std::error_code(value, hpx::get_hpx_category()),
            std::error_code(value, hpx::get_lightweight_hpx_category()),
            std::error_code(value, hpx::get_hpx_rethrow_category()),
            std::error_code(
                value, hpx::get_lightweight_hpx_rethrow_category())};
    };

    for (std::error_code const& ec : errors_of(hpx::error::network_error))
    {
        int asked = 0;
        HPX_TEST(!dijkstra_destination_gone(ec, [&] {
            ++asked;
            return true;
        }));
        HPX_TEST_EQ(asked, 0);
    }

    // a system error with the same value isn't an HPX disconnect
    std::error_code const system_error(
        static_cast<int>(hpx::error::locality_was_disconnected),
        std::system_category());
    HPX_TEST(!dijkstra_destination_gone(system_error, [] { return true; }));

    for (std::error_code const& ec :
        errors_of(hpx::error::locality_was_disconnected))
    {
        // a live locality whose connection was reset
        HPX_TEST(!dijkstra_destination_gone(ec, [] { return false; }));
        // a locality that is gone
        HPX_TEST(dijkstra_destination_gone(ec, [] { return true; }));
    }

    // Replay two probes: in the first, the send to locality 3 fails with a
    // network error, in the second it succeeds. The first probe ends black,
    // the second, whose ring holds locality 3 again, reaches it and ends
    // white.
    constexpr std::uint32_t initiating_locality_id = 0;
    std::error_code const reset(
        static_cast<int>(hpx::error::network_error), hpx::get_hpx_category());

    auto const run_probe = [&](bool const send_fails) {
        bool token_black = false;
        bool reached_3 = false;
        std::uint32_t at = initiating_locality_id;
        do
        {
            bool black = false;
            auto const target = dijkstra_forward_token(full_ring, at,
                initiating_locality_id, [&](std::uint32_t const to) {
                    if (to == 3 && send_fails)
                    {
                        black = dijkstra_color_after_failed_send(black,
                            dijkstra_destination_gone(
                                reset, [] { return false; }));
                        return false;
                    }
                    reached_3 = reached_3 || to == 3;
                    token_black = token_black || black;
                    black = false;
                    return true;
                });
            HPX_TEST(target.has_value());
            if (!target)
            {
                break;
            }
            at = *target;
        } while (at != initiating_locality_id);
        return std::make_pair(token_black, reached_3);
    };

    auto const [first_black, first_reached] = run_probe(true);
    HPX_TEST(first_black);
    HPX_TEST(!first_reached);

    auto const [second_black, second_reached] = run_probe(false);
    HPX_TEST(!second_black);
    HPX_TEST(second_reached);
}

// An older probe consumed the color and was then abandoned. Its private
// observation cannot advance the baseline of the probe the root accepts.
void test_abandoned_probe_color()
{
    hpx::components::server::detail::dijkstra_worker_activity worker;
    std::uint64_t abandoned = 0;
    std::uint64_t current = 0;
    HPX_TEST(worker.observe(true, abandoned));
    HPX_TEST(worker.observe(false, current));
    HPX_TEST(!worker.observe(false, current));

    // A delayed retry of the abandoned probe samples fresh activity after
    // the newer probe passed. The next probe still sees that activity.
    HPX_TEST(worker.observe(true, abandoned));
    HPX_TEST(worker.observe(false, current));
    HPX_TEST(!worker.observe(false, current));
}

void test_timeout_only_probe_budget()
{
    hpx::components::server::detail::dijkstra_probe_bound bound;
    HPX_TEST(bound.retry(false, true));
    HPX_TEST_EQ(bound.uncertain, std::size_t{1});
    HPX_TEST(bound.retry(true, true));
    HPX_TEST_EQ(bound.uncertain, std::size_t{0});
    HPX_TEST(bound.retry(false, true));
    HPX_TEST(!bound.retry(false, false));
}

int main()
{
    test_abandoned_probe_color();
    test_timeout_only_probe_budget();
    test_immediate_neighbor_alive();
    test_one_dead_intermediate_locality();
    test_all_intermediates_dead_reaches_initiator();
    test_fallback_to_initiator_also_unreachable();
    test_wrap_around();
    test_ring_with_gaps();
    test_not_part_of_ring();
    test_undeliverable_probes_are_bounded();
    test_bound_reached_only_when_nothing_is_reachable();
    test_send_timeout_limits();
    test_color_after_failed_send();
    test_timed_out_send_makes_the_probe_unsuccessful();
    test_return_timeout();
    test_extended_return_timeout();
    test_initial_send_timeout();
    test_extended_send_timeout();
    test_count_send_timeouts();
    test_send_limit_grows_until_sends_complete();
    test_skipped_live_locality_is_not_undeliverable();
    test_send_error_to_live_locality();

    return hpx::util::report_errors();
}
