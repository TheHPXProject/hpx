//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/parcelset_base.hpp>

#include <cstddef>
#include <cstdint>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <chrono>
#include <functional>
#include <limits>
#include <optional>
#include <system_error>
#include <utility>
#include <vector>
#endif

namespace hpx::components::server::detail {

    // Each token starts with the observations from the last token the
    // initiator accepted. Sampling a black worker advances its generation:
    // an abandoned token can clear the color bit but cannot acknowledge
    // that generation on behalf of another token.
    HPX_CXX_EXPORT struct dijkstra_worker_activity
    {
        std::uint64_t generation = 0;

        constexpr bool observe(bool black, std::uint64_t& observed) noexcept
        {
            if (black)
                ++generation;
            return std::exchange(observed, generation) != generation;
        }
    };

    HPX_CXX_EXPORT struct dijkstra_probe_bound
    {
        std::size_t uncertain = 0;

        // Work takes precedence over a timeout in the same probe.
        constexpr bool retry(bool black, bool timed_out) noexcept
        {
            if (black)
            {
                uncertain = 0;
                return true;
            }
            if (timed_out)
            {
                ++uncertain;
                return true;
            }
            return false;
        }
    };

#if defined(HPX_HAVE_NETWORKING)
    HPX_CXX_EXPORT HPX_EXPORT void dijkstra_drop_token_for_testing(
        bool) noexcept;
    HPX_CXX_EXPORT HPX_EXPORT std::uint32_t
    dijkstra_timeout_bound_hits_for_testing() noexcept;
#endif

    /// \brief Whether the initiator should initiate another termination probe.
    ///
    /// A probe that leaves the initiator black means some locality was still
    /// active, and rule 3 requires a further probe; that repetition is
    /// deliberately unbounded. A probe that could not be handed to any
    /// locality is a different case: the ring is missing a locality, so
    /// repeating the probe cannot deliver it. Those are bounded, letting
    /// shutdown proceed with a diagnostic instead of probing until the process
    /// is killed (see dijkstra_count_undeliverable_probe() for what counts).
    ///
    /// \param initiator_black           Whether the probe left the initiator
    ///                                  black, i.e. the probe was unsuccessful.
    /// \param undeliverable_probes      Number of consecutive probes that
    ///                                  could not be handed to any locality
    ///                                  other than the initiator itself.
    /// \param max_undeliverable_probes  Bound on that count.
    ///
    /// \return true if another probe should be initiated.
    HPX_CXX_EXPORT constexpr bool dijkstra_should_reprobe(
        bool const initiator_black, std::size_t const undeliverable_probes,
        std::size_t const max_undeliverable_probes) noexcept
    {
        return initiator_black &&
            undeliverable_probes < max_undeliverable_probes;
    }

    /// \brief The outcome of an attempt to hand the termination detection
    ///        token to another locality.
    HPX_CXX_EXPORT enum class dijkstra_send_result : std::uint8_t {
        /// The token was handed over.
        sent,

        /// The destination is gone: it was disconnected, or it has left
        /// AGAS. It can't do any work anymore, and may be skipped.
        destination_gone,

        /// The send failed for any other reason. This proves nothing about
        /// the destination, which may be alive and busy.
        failed,

        /// The send did not complete within the time limit. Like failed,
        /// this proves nothing about the destination. It is told apart from
        /// failed so that the initiator can grow the time limit for the next
        /// probe (see dijkstra_extended_send_timeout()).
        timed_out
    };

    /// \brief The number of consecutive undeliverable probes after a probe of
    ///        the initiator (see dijkstra_should_reprobe()).
    ///
    /// A probe that reached another locality ends the sequence. A probe that
    /// reached no other locality counts towards the bound only if every
    /// locality it skipped is confirmed gone (disconnected, or left AGAS):
    /// then the ring really is missing those localities, and probing again
    /// won't change that. A probe that skipped a locality the send to which
    /// failed otherwise, or did not complete in time, does not count: that
    /// locality is still registered, and may be alive and busy. Letting such
    /// probes run into the bound would end termination detection, and let
    /// shutdown run the pre-shutdown functions, while it may still have work.
    /// Such a probe is unsuccessful (see dijkstra_color_after_failed_send()),
    /// and the next probe asks the locality again. It leaves the count
    /// unchanged, so it neither counts towards the bound nor resets it.
    ///
    /// \note  This keeps the initiator probing for as long as a locality that
    ///        doesn't take the token stays registered in AGAS, even if it is
    ///        dead. Bounding those probes is a separate matter.
    ///
    /// \param undeliverable_probes    The count before the probe.
    /// \param reached_other_locality  Whether the probe was handed to a
    ///                                locality other than the initiator.
    /// \param skipped_live_locality   Whether a send of the probe failed with
    ///                                dijkstra_send_result::failed or
    ///                                dijkstra_send_result::timed_out.
    ///
    /// \return The count after the probe.
    HPX_CXX_EXPORT constexpr std::size_t dijkstra_count_undeliverable_probe(
        std::size_t const undeliverable_probes,
        bool const reached_other_locality,
        bool const skipped_live_locality) noexcept
    {
        if (reached_other_locality)
        {
            return 0;
        }
        if (skipped_live_locality)
        {
            return undeliverable_probes;
        }
        return undeliverable_probes + 1;
    }

    /// \brief The smallest and the largest accepted value of
    ///        hpx.termination_detection.send_timeout, in milliseconds.
    ///
    /// A timeout below one millisecond would give up every send that doesn't
    /// complete at once. The upper limit (one day) is far beyond any sensible
    /// time limit for handing over a token, and keeps the derived durations
    /// (see dijkstra_return_timeout()) and the deadlines computed from them
    /// well within the range of the clocks' nanosecond counts. The limits
    /// derived from hpx.agas.rpc_timeout are kept within the same range (see
    /// dijkstra_clamp_send_timeout()).
    HPX_CXX_EXPORT inline constexpr std::int64_t dijkstra_min_send_timeout_ms =
        1;
    HPX_CXX_EXPORT inline constexpr std::int64_t dijkstra_max_send_timeout_ms =
        86'400'000;

    /// \brief Whether \p timeout_ms is an accepted value of
    ///        hpx.termination_detection.send_timeout.
    HPX_CXX_EXPORT constexpr bool dijkstra_valid_send_timeout(
        std::int64_t const timeout_ms) noexcept
    {
        return timeout_ms >= dijkstra_min_send_timeout_ms &&
            timeout_ms <= dijkstra_max_send_timeout_ms;
    }

    /// \brief \p timeout, moved into the range of accepted send time limits
    ///        (see dijkstra_min_send_timeout_ms and
    ///        dijkstra_max_send_timeout_ms).
    ///
    /// Used for the limits derived from hpx.agas.rpc_timeout, which has a
    /// range of its own: a very short RPC timeout must not lead to a send
    /// limit below one millisecond, a very long one not to limits beyond
    /// those dijkstra_return_timeout() is meant for.
    HPX_CXX_EXPORT constexpr std::chrono::milliseconds
    dijkstra_clamp_send_timeout(
        std::chrono::milliseconds const timeout) noexcept
    {
        return std::chrono::milliseconds((std::clamp) (timeout.count(),
            static_cast<std::chrono::milliseconds::rep>(
                dijkstra_min_send_timeout_ms),
            static_cast<std::chrono::milliseconds::rep>(
                dijkstra_max_send_timeout_ms)));
    }

    /// \brief The share of hpx.agas.rpc_timeout the token send limit starts
    ///        with, unless hpx.termination_detection.send_timeout is set: the
    ///        limit starts at the RPC timeout divided by this number.
    ///
    /// A token is a single small parcel, it should be handed over well
    /// within the time AGAS grants a whole request; with the default RPC
    /// timeout (60 s), the limit starts at 3.75 s. The limit grows from
    /// there if sends keep timing out, up to the RPC timeout itself (see
    /// dijkstra_extended_send_timeout()).
    HPX_CXX_EXPORT inline constexpr std::chrono::milliseconds::rep
        dijkstra_send_timeout_rpc_divisor = 16;

    /// \brief The token send limit a termination detection round starts with
    ///        if hpx.termination_detection.send_timeout is not set.
    ///
    /// \param rpc_timeout  The AGAS RPC timeout (hpx.agas.rpc_timeout).
    ///
    /// \return \p rpc_timeout divided by dijkstra_send_timeout_rpc_divisor,
    ///         within the accepted range (see dijkstra_clamp_send_timeout()).
    HPX_CXX_EXPORT constexpr std::chrono::milliseconds
    dijkstra_initial_send_timeout(
        std::chrono::milliseconds const rpc_timeout) noexcept
    {
        return dijkstra_clamp_send_timeout(
            rpc_timeout / dijkstra_send_timeout_rpc_divisor);
    }

    /// \brief The color a locality takes on after it failed to hand the token
    ///        to another locality.
    ///
    /// The locality whitened itself before the send (rule 5), so a retry, to
    /// the next locality in the ring, has to carry its old color again
    /// (\p was_black).
    ///
    /// A send that failed because the destination is confirmed gone (it was
    /// disconnected or has left AGAS, \p destination_gone) skips a locality
    /// that can't do any work anymore, the probe keeps its color. A send that
    /// failed otherwise, or did not complete in time, proves nothing about
    /// the destination: it may as well be alive and busy, e.g. if its
    /// parcelport makes progress only while its worker threads are idle, or
    /// if the connection to it failed for a transient reason. Skipping it
    /// could let a white probe pass a locality that is still active, and end
    /// termination detection too early. Such a skip makes the locality, and
    /// with that the token it hands on, black: the probe is unsuccessful, and
    /// the next probe (with a ring built anew) asks the locality again.
    ///
    /// \param was_black         Whether the locality was black before the
    ///                          send.
    /// \param destination_gone  Whether the send failed because the
    ///                          destination is gone.
    ///
    /// \return true if the locality is black after the failed send.
    HPX_CXX_EXPORT constexpr bool dijkstra_color_after_failed_send(
        bool const was_black, bool const destination_gone,
        bool const timed_out = false) noexcept
    {
        return was_black || (!destination_gone && !timed_out);
    }

    /// \brief Whether a token send that completed with the given error
    ///        skipped a destination that is gone (see
    ///        dijkstra_color_after_failed_send()).
    ///
    /// Only hpx::error::locality_was_disconnected can mean that the
    /// destination is gone, any other error proves nothing about it. Neither
    /// does that error alone: the parcel layer reports the errors of a
    /// connection whose peer went away like this also for a peer that is
    /// still alive (a reset connection, for instance). So the destination is
    /// asked about then: it counts as gone only if it is known to be gone
    /// (disconnected, or no longer registered with AGAS).
    ///
    /// \param ec          The error the send completed with.
    /// \param known_gone  Called without arguments, returns whether the
    ///                    destination is known to be gone. Called only for
    ///                    hpx::error::locality_was_disconnected.
    ///
    /// \return true if the destination is gone, the probe may skip it with
    ///         its color kept; false if the probe is unsuccessful.
    HPX_CXX_EXPORT template <typename KnownGone>
    bool dijkstra_destination_gone(
        std::error_code const& ec, KnownGone&& known_gone)
    {
        return hpx::parcelset::is_locality_lost_error(ec) &&
            HPX_FORWARD(KnownGone, known_gone)();
    }

    /// \brief How long the initiator waits for the token of a probe to come
    ///        back to it.
    ///
    /// A locality forwards the token promptly: it waits at most
    /// \p passivity_check for its own threads to finish (and passes a black
    /// token on if they don't), then hands the token to the next locality,
    /// which takes at most \p send_timeout for a send that succeeds. A send
    /// that takes longer makes the probe unsuccessful anyway (see
    /// dijkstra_color_after_failed_send()). So a probe that could end
    /// termination detection completes within one such step per locality in
    /// the ring, and a token that doesn't come back within that time either
    /// is lost (a locality failed after it received it) or belongs to an
    /// unsuccessful probe. In both cases the initiator gives up waiting and
    /// starts another probe, which is what an unsuccessful probe leads to
    /// anyway.
    ///
    /// \param ring_size        The number of localities in the ring of the
    ///                         probe, the initiator included.
    /// \param send_timeout     The time limit for a send in this probe (see
    ///                         dijkstra_extended_send_timeout()); at least
    ///                         one millisecond.
    /// \param passivity_check  How long a locality waits for its threads to
    ///                         finish before it hands the token on.
    ///
    /// \return The time limit, at most one year (it saturates there instead
    ///         of overflowing for huge rings).
    HPX_CXX_EXPORT constexpr std::chrono::milliseconds dijkstra_return_timeout(
        std::size_t const ring_size,
        std::chrono::milliseconds const send_timeout,
        std::chrono::milliseconds const passivity_check) noexcept
    {
        constexpr std::chrono::milliseconds max_timeout =
            std::chrono::hours(24 * 365);

        // the time one locality may take to pass the token on
        std::chrono::milliseconds const step = send_timeout + passivity_check;
        if (step.count() <= 0)
        {
            return max_timeout;    // not a valid input, don't divide by it
        }

        // A ring holds the initiator at least.
        std::size_t const steps = (std::max) (ring_size, std::size_t(1));
        if (steps > static_cast<std::size_t>(max_timeout / step))
        {
            return max_timeout;
        }
        return step * static_cast<std::chrono::milliseconds::rep>(steps);
    }

    /// The most times dijkstra_extended_return_timeout() doubles the time
    /// limit: up to 64 times the limit of dijkstra_return_timeout().
    HPX_CXX_EXPORT inline constexpr std::size_t
        dijkstra_max_return_timeout_doublings = 6;

    /// \brief The time limit for the token of a probe to come back, after
    ///        \p expired_returns probes in a row whose tokens didn't come
    ///        back in time.
    ///
    /// dijkstra_return_timeout() assumes that a locality hands the token on
    /// within its send time limit, but a send that completed locally doesn't
    /// bound when the action runs on the receiving locality. On a slow or
    /// loaded system, healthy localities may keep returning the token just
    /// after that limit, and every such probe would end unsuccessful, without
    /// end. So the limit doubles after every probe whose token didn't come
    /// back in time, up to dijkstra_max_return_timeout_doublings times, and
    /// goes back to \p base once a token came back.
    ///
    /// \param base             The limit of dijkstra_return_timeout().
    /// \param expired_returns  The number of probes in a row whose tokens
    ///                         didn't come back in time.
    ///
    /// \return The time limit, at most one year.
    HPX_CXX_EXPORT constexpr std::chrono::milliseconds
    dijkstra_extended_return_timeout(std::chrono::milliseconds const base,
        std::size_t const expired_returns) noexcept
    {
        constexpr std::chrono::milliseconds max_timeout =
            std::chrono::hours(24 * 365);

        std::chrono::milliseconds timeout = (std::min) (base, max_timeout);
        std::size_t const doublings =
            (std::min) (expired_returns, dijkstra_max_return_timeout_doublings);
        for (std::size_t i = 0; i != doublings; ++i)
        {
            if (timeout > max_timeout / 2)
            {
                return max_timeout;
            }
            timeout *= 2;
        }
        return timeout;
    }

    /// \brief The time limit for handing the token to another locality in a
    ///        probe, after \p timed_out_probes probes in a row in which a
    ///        token send timed out.
    ///
    /// A send that doesn't complete within the limit makes the probe
    /// unsuccessful (see dijkstra_color_after_failed_send()), and it leaves
    /// the sender black, which makes the next probe unsuccessful as well. If
    /// the limit stayed fixed, a link that is consistently slower than the
    /// limit (a loaded system, localities sharing a core, a connection that
    /// is set up only when the first token is sent) would make every probe
    /// unsuccessful, and termination detection would never end. So the
    /// limit doubles after every probe with a timed-out send, until sends
    /// complete in time, and goes back to \p start once the probes are
    /// without one again (see dijkstra_count_send_timeouts() for what
    /// counts). It doesn't grow beyond \p cap (hpx.agas.rpc_timeout): a
    /// send that takes longer than an AGAS request may take is not just
    /// slow.
    ///
    /// \param start             The limit the probes start with (see
    ///                          dijkstra_initial_send_timeout(), or the
    ///                          value of
    ///                          hpx.termination_detection.send_timeout).
    /// \param cap               The limit the doubling stops at. If \p start
    ///                          exceeds it already, \p start is used: the
    ///                          limit never shrinks below the start value.
    /// \param timed_out_probes  The number of probes in a row in which a
    ///                          token send timed out; 0 yields \p start.
    ///
    /// \return The time limit, from \p start to (std::max)(start, cap).
    HPX_CXX_EXPORT constexpr std::chrono::milliseconds
    dijkstra_extended_send_timeout(std::chrono::milliseconds const start,
        std::chrono::milliseconds const cap,
        std::size_t const timed_out_probes) noexcept
    {
        // A start value that can't grow (not a valid input) would keep the
        // loop below from ever reaching the cap, and one at or above the cap
        // has nothing to grow to.
        if (start.count() <= 0 || start >= cap)
        {
            return start;
        }

        // Doubling stops at the cap, so the loop runs at most as many times
        // as the cap's count has bits, however large the count of probes.
        // The check before each doubling keeps the multiplication from
        // overflowing, even for a cap close to the largest representable
        // duration.
        std::chrono::milliseconds timeout = start;
        for (std::size_t i = 0; i != timed_out_probes; ++i)
        {
            if (timeout > cap / 2)
            {
                return cap;
            }
            timeout *= 2;
        }
        return timeout;
    }

    /// \brief The number of probes in a row without a timed-out token send
    ///        after which the send limit goes back to its starting value
    ///        (see dijkstra_count_send_timeouts()).
    HPX_CXX_EXPORT inline constexpr std::size_t
        dijkstra_send_timeout_reset_probes = 2;

    /// \brief What the initiator keeps track of to choose the token send
    ///        limit of its next probe (see dijkstra_extended_send_timeout()).
    HPX_CXX_EXPORT struct dijkstra_send_timeout_count
    {
        /// The number of probes with a timed-out send since the last reset:
        /// the number of times the limit is doubled.
        std::size_t timed_out_probes = 0;

        /// The number of probes in a row without a timed-out send.
        std::size_t probes_without_timeout = 0;
    };

    /// \brief Updates \p count after a probe of the initiator.
    ///
    /// A probe with a timed-out send (one of the initiator's own sends, or
    /// one that a locality reported along with the token) doubles the limit
    /// once more. The limit goes back to its starting value only after
    /// dijkstra_send_timeout_reset_probes probes in a row without one, not
    /// after the first: a timed-out send leaves effects behind that make the
    /// next probe unsuccessful even if all of its sends complete in time.
    /// The sender is left black (see dijkstra_color_after_failed_send()),
    /// and the threads that are still busy with the late send, or with
    /// retries of it, keep their locality from being passive for a while
    /// (which makes the token it hands on black as well). Going back to the
    /// starting value after such a probe would let the sends of the next
    /// probe time out again, and so on, possibly without end. A locality
    /// reports a color that is due to a timed-out send along with the token,
    /// but it can't tell a lack of passivity caused by those threads from
    /// one caused by work of the application.
    ///
    /// A probe whose token didn't come back in time (\p token_returned is
    /// false) and that had no timed-out send of the initiator itself tells
    /// neither way: the token, which would report the timed-out sends of
    /// the other localities, is missing. It leaves \p count unchanged.
    ///
    /// \param count           The count before the probe.
    /// \param send_timed_out  Whether a send of the probe timed out, as far
    ///                        as the initiator knows.
    /// \param token_returned  Whether the token of the probe came back.
    ///
    /// \return The count after the probe. Neither number overflows.
    HPX_CXX_EXPORT constexpr dijkstra_send_timeout_count
    dijkstra_count_send_timeouts(dijkstra_send_timeout_count count,
        bool const send_timed_out, bool const token_returned) noexcept
    {
        constexpr std::size_t max_count =
            (std::numeric_limits<std::size_t>::max)();

        if (send_timed_out)
        {
            if (count.timed_out_probes != max_count)
            {
                ++count.timed_out_probes;
            }
            count.probes_without_timeout = 0;
        }
        else if (token_returned)
        {
            if (count.probes_without_timeout != max_count)
            {
                ++count.probes_without_timeout;
            }
            if (count.probes_without_timeout >=
                dijkstra_send_timeout_reset_probes)
            {
                count.timed_out_probes = 0;
            }
        }
        return count;
    }

    /// \brief Builds the ring the termination detection token travels.
    ///
    /// The initiator builds the ring from the localities it knows of at the
    /// start of each probe and sends it along with the token, so that every
    /// locality forwards the token over the same ring, whatever localities it
    /// knows of itself. Locality ids are not contiguous once a locality has
    /// gone away (e.g. after hpx::force_disconnect()), and a locality
    /// connecting later gets a higher id than all others, so the ring is made
    /// of the ids themselves rather than of a range of ids.
    ///
    /// \param locality_ids  The ids of the localities to include, in any
    ///                      order, duplicates allowed.
    ///
    /// \return The ids, highest first, without duplicates.
    HPX_CXX_EXPORT inline std::vector<std::uint32_t> dijkstra_make_ring(
        std::vector<std::uint32_t> locality_ids)
    {
        std::ranges::sort(locality_ids, std::ranges::greater{});
        auto const duplicates = std::ranges::unique(locality_ids);
        locality_ids.erase(duplicates.begin(), duplicates.end());
        return locality_ids;
    }

    /// \brief Pure ring-walk decision logic used while forwarding the Dijkstra
    ///        termination detection token.
    ///
    /// Hands the token to the entries of \p ring that follow \p locality_id,
    /// in ring order and wrapping around from the last entry to the first,
    /// until one of the sends succeeds. The walk ends with
    /// \p initiating_locality_id, which is always the last candidate: a token
    /// that can't be handed to any locality in between goes back to the
    /// initiator directly. Each entry is tried at most once.
    ///
    /// The actual network operation is injected through \p send_token so that
    /// this ring-walk logic can be exercised without any dependency on AGAS,
    /// parcels, or the applier.
    ///
    /// \tparam SendToken   Callable invocable as
    ///                     `bool(std::uint32_t target_locality_id)` that
    ///                     returns true if the token was successfully handed
    ///                     off to that locality.
    ///
    /// \param ring                    The ring the initiator built for this
    ///                                probe (see dijkstra_make_ring()); it
    ///                                contains \p initiating_locality_id.
    /// \param locality_id             The locality the token is at.
    /// \param initiating_locality_id  The locality that initiated the probe.
    /// \param send_token              Callable used to attempt handing off
    ///                                the token to a candidate locality.
    ///
    /// \return The id of the locality the token was handed to, or no value if
    ///         every send failed, the one to the initiator included (the caller
    ///         is then responsible for any further attempts). No send is
    ///         attempted if \p locality_id is not part of \p ring, i.e. the
    ///         token is not for this locality.
    ///
    /// \note   The send to the initiator is local, and always succeeds, when
    ///         the initiator itself forwards the token, which happens when
    ///         no other locality accepted it. The caller can tell from the
    ///         returned id.
    HPX_CXX_EXPORT template <typename SendToken>
    std::optional<std::uint32_t> dijkstra_forward_token(
        std::vector<std::uint32_t> const& ring, std::uint32_t const locality_id,
        std::uint32_t const initiating_locality_id, SendToken&& send_token)
    {
        auto const here = std::ranges::find(ring, locality_id);
        if (here == ring.end())
        {
            return std::nullopt;
        }

        // Walk the entries following this locality, wrapping around, until
        // the walk reaches the initiator (tried as the last candidate) or
        // gets back to this locality (if the initiator is missing from the
        // ring, which the initiator never does).
        std::size_t const size = ring.size();
        std::size_t pos = static_cast<std::size_t>(here - ring.begin());
        for (std::size_t step = 1; step != size; ++step)
        {
            pos = (pos + 1) % size;
            std::uint32_t const target = ring[pos];
            if (send_token(target))
            {
                return target;
            }
            if (target == initiating_locality_id)
            {
                break;
            }
        }
        return std::nullopt;
    }
}    // namespace hpx::components::server::detail
