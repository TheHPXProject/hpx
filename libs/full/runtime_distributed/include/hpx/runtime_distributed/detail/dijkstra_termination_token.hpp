//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace hpx::components::server::detail {

    /// \brief Whether the initiator should initiate another termination probe.
    ///
    /// A probe that leaves the initiator black means some locality was still
    /// active, and rule 3 requires a further probe; that repetition is
    /// deliberately unbounded. A probe that could not be handed to any
    /// locality is a different case: the ring is missing a locality, so
    /// repeating the probe cannot deliver it. Those are bounded, letting
    /// shutdown proceed with a diagnostic instead of probing until the process
    /// is killed.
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
