//  Copyright (c) 2026 Anshuman Agrawal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/modules/naming_base.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <limits>
#endif

namespace hpx::collectives::detail::engine {

    inline void combine_hash(std::size_t& seed, std::uint64_t value) noexcept
    {
        seed ^= std::hash<std::uint64_t>{}(value) + 0x9e3779b9U + (seed << 6U) +
            (seed >> 2U);
    }

    /// Stable server identity across copies with different credit bits.
    HPX_CXX_EXPORT struct comm_key
    {
        std::uint64_t msb = 0;
        std::uint64_t lsb = 0;

        /// \pre id refers to a resolved communicator server.
        [[nodiscard]] static comm_key from_id(hpx::id_type const& id)
        {
            auto const& gid = id.get_gid();
            return {hpx::naming::detail::strip_internal_bits_from_gid(
                        gid.get_msb()),
                gid.get_lsb()};
        }

        bool operator==(comm_key const&) const noexcept = default;
        bool operator!=(comm_key const&) const noexcept = default;

        struct hash
        {
            std::size_t operator()(comm_key const& key) const noexcept
            {
                std::size_t seed = std::hash<std::uint64_t>{}(key.msb);
                combine_hash(seed, key.lsb);
                return seed;
            }
        };

        template <typename Archive>
        void serialize(Archive& ar, unsigned)
        {
            ar & msb & lsb;
        }
    };

    HPX_CXX_EXPORT enum class op_kind : std::uint8_t {
        barrier,
        broadcast,
        reduce,
        all_reduce,
        gather,
        all_gather,
        scatter,
        all_to_all,
        inclusive_scan,
        exclusive_scan
    };

    HPX_CXX_EXPORT enum class msg_flags : std::uint8_t {
        none = 0,
        error = 1,
        locality_lost = 2,    ///< an error caused by a lost locality
        mismatch = 3          ///< the sites use different operations
    };

    /// The sender of an error that no other site has reported.
    HPX_CXX_EXPORT inline constexpr std::uint32_t unknown_sender =
        (std::numeric_limits<std::uint32_t>::max)();

    /// One operation at one site. Several sites may share a locality.
    ///
    /// A generation is used by one operation only. The kind is not part of the
    /// identity: sites that disagree on it are found out, unless the message
    /// that shows it arrives after its destination has finished.
    HPX_CXX_EXPORT struct registry_key
    {
        comm_key comm;
        std::uint32_t dest_site;
        std::uint64_t gen;
        op_kind kind;

        bool operator==(registry_key const& rhs) const noexcept
        {
            return comm == rhs.comm && dest_site == rhs.dest_site &&
                gen == rhs.gen;
        }

        struct hash
        {
            std::size_t operator()(registry_key const& key) const noexcept
            {
                std::size_t seed = comm_key::hash{}(key.comm);
                combine_hash(seed, key.dest_site);
                combine_hash(seed, key.gen);
                return seed;
            }
        };
    };
}    // namespace hpx::collectives::detail::engine
