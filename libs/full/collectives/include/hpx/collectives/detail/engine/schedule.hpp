//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <vector>
#endif

namespace hpx::collectives::detail::engine {

    HPX_CXX_EXPORT enum class combine_kind : std::uint8_t {
        none = 0,    ///< Wait for all listed receives, ignoring their values.
        /// Fold incoming values and local value in ascending rank order.
        reduce,
        ordered_left,    ///< Apply op(incoming, accumulator).
        place,           ///< Store by sender index.
        take             ///< Replace the accumulator with the received value.
    };

    /// Send before combining. A sliced send to peer j selects element
    /// payload_index + j. Otherwise send the accumulator unchanged.
    HPX_CXX_EXPORT struct step
    {
        std::vector<std::uint32_t> send_to;
        std::vector<std::uint32_t> recv_from;
        combine_kind combine = combine_kind::none;
        std::uint32_t payload_index = 0;
        bool scatter_slice = false;
    };

    /// One site's instructions. The round index is the wire tag, so retain
    /// idle steps before any later exchange. All indices are logical ranks.
    HPX_CXX_EXPORT struct program
    {
        std::uint32_t num_sites = 0;
        std::uint32_t this_site = 0;
        std::uint32_t root = 0;
        std::vector<step> rounds;
    };

    /// Fold excess ranks, exchange within the core, then return the result.
    HPX_CXX_EXPORT HPX_EXPORT program recursive_multiplying(
        std::uint32_t num_sites, std::uint32_t this_site,
        std::uint32_t radix = 2);

    /// Propagate the root value along a binomial tree over contiguous ranges of
    /// sites, so neighboring sites exchange most messages for any root.
    HPX_CXX_EXPORT HPX_EXPORT program binomial_broadcast(
        std::uint32_t num_sites, std::uint32_t this_site, std::uint32_t root);

    /// Gather by sender. For reduce, only the root subsequently folds.
    HPX_CXX_EXPORT HPX_EXPORT program star_gather(
        std::uint32_t num_sites, std::uint32_t this_site, std::uint32_t root);

    /// Send each destination its own element from the root.
    HPX_CXX_EXPORT HPX_EXPORT program star_scatter(
        std::uint32_t num_sites, std::uint32_t this_site, std::uint32_t root);

    /// Select sliced sends for all-to-all and whole values for all-gather.
    HPX_CXX_EXPORT HPX_EXPORT program all_pairs(
        std::uint32_t num_sites, std::uint32_t this_site, bool scatter_slice);

    /// Ordered prefix exchange with doubling distances.
    HPX_CXX_EXPORT HPX_EXPORT program kogge_stone_inclusive_scan(
        std::uint32_t num_sites, std::uint32_t this_site);

    /// Shift first, then compute ordered prefixes among sites 1 through n-1.
    HPX_CXX_EXPORT HPX_EXPORT program kogge_stone_exclusive_scan(
        std::uint32_t num_sites, std::uint32_t this_site);

    /// Exchange synchronization messages at doubling distances.
    HPX_CXX_EXPORT HPX_EXPORT program dissemination_barrier(
        std::uint32_t num_sites, std::uint32_t this_site);
}    // namespace hpx::collectives::detail::engine
