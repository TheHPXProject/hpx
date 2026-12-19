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
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

using hpx::components::server::detail::dijkstra_color_after_failed_send;
using hpx::components::server::detail::dijkstra_forward_token;
using hpx::components::server::detail::dijkstra_make_ring;
using hpx::components::server::detail::dijkstra_max_send_timeout_ms;
using hpx::components::server::detail::dijkstra_min_send_timeout_ms;
using hpx::components::server::detail::dijkstra_return_timeout;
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

            if (target && *target != initiating_locality_id)
            {
                undeliverable = 0;
            }
            else
            {
                ++undeliverable;
            }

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
//     limit are rejected; the default is accepted.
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
    HPX_TEST(dijkstra_valid_send_timeout(10000));    // the default
    HPX_TEST(dijkstra_valid_send_timeout(dijkstra_max_send_timeout_ms));

    // The largest accepted value is a valid duration in nanoseconds.
    HPX_TEST(std::chrono::milliseconds(dijkstra_max_send_timeout_ms) <
        std::chrono::duration_cast<std::chrono::milliseconds>(
            (std::chrono::nanoseconds::max) ()));
}

// 11. A failed send restores the color the locality had before it whitened
//     itself for the send. A send that timed out also makes it black: the
//     destination may be alive and busy, and the probe must not succeed
//     without it. A destination that is gone can't do any work anymore, and
//     skipping it keeps the color.
void test_color_after_failed_send()
{
    HPX_TEST(!dijkstra_color_after_failed_send(false, false));
    HPX_TEST(dijkstra_color_after_failed_send(true, false));
    HPX_TEST(dijkstra_color_after_failed_send(false, true));
    HPX_TEST(dijkstra_color_after_failed_send(true, true));
}

// 12. A probe that skips a locality because the send to it timed out comes
//     back black, so the initiator probes again, while a probe that skips a
//     locality that is gone may still succeed. This replays the ring walk of
//     every locality with the color rule above. Locality 3 is the one the
//     sends fail for.
void test_timed_out_send_makes_the_probe_unsuccessful()
{
    constexpr std::uint32_t initiating_locality_id = 0;

    auto const run_probe = [&](bool const timed_out) {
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
                        black =
                            dijkstra_color_after_failed_send(black, timed_out);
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

    HPX_TEST(run_probe(true));      // timed out: unsuccessful probe
    HPX_TEST(!run_probe(false));    // gone: the probe may succeed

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

int main()
{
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

    return hpx::util::report_errors();
}
