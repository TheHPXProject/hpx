//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/collectives/config/defines.hpp>

#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/serialization.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <type_traits>
#include <vector>
#endif

namespace hpx::collectives::detail {

    HPX_CXX_EXPORT class HPX_EXPORT collective_engine;
    struct shm_state;
}    // namespace hpx::collectives::detail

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

    HPX_CXX_EXPORT enum class op_kind : std::uint8_t
    {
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

    HPX_CXX_EXPORT enum class msg_phase : std::uint8_t
    {
        mailbox = 0,
        shm_up_overflow = 1,
        shm_down_overflow = 2,
        inter_node = 3,
        shm_claim = 4
    };

    HPX_CXX_EXPORT enum class msg_flags : std::uint8_t
    {
        none = 0,
        error = 1
    };

    /// Multiple logical destinations may share the same locality.
    HPX_CXX_EXPORT struct registry_key
    {
        comm_key comm;
        std::uint32_t dest_site;
        std::uint64_t gen;
        op_kind kind;
        msg_phase phase;

        bool operator==(registry_key const&) const noexcept = default;

        struct hash
        {
            std::size_t operator()(registry_key const& key) const noexcept
            {
                std::size_t seed = comm_key::hash{}(key.comm);
                combine_hash(seed, key.dest_site);
                combine_hash(seed, key.gen);
                combine_hash(seed, static_cast<std::uint8_t>(key.kind));
                combine_hash(seed, static_cast<std::uint8_t>(key.phase));
                return seed;
            }
        };
    };

    /// Canonical op_kind used for msg_phase::shm_claim keys so at most one SHM
    /// collective can claim a (communicator, site, generation) across all ops.
    HPX_CXX_EXPORT inline constexpr op_kind shm_claim_kind = op_kind::barrier;

    /// The slot codec reconstructs a value from its object representation.
    HPX_CXX_EXPORT template <typename T>
    struct is_shm_bitwise_scalar
      : std::bool_constant<std::is_trivially_copyable_v<T> &&
            hpx::traits::is_bitwise_serializable_v<T> &&
            !std::is_pointer_v<T> && !std::is_member_pointer_v<T> &&
            !std::is_reference_v<T> && std::is_default_constructible_v<T> &&
            std::is_copy_assignable_v<T> && std::is_move_assignable_v<T> &&
            !std::is_same_v<std::remove_cv_t<T>, bool>>
    {
    };

    HPX_CXX_EXPORT template <typename T>
    inline constexpr bool is_shm_bitwise_scalar_v =
        is_shm_bitwise_scalar<T>::value;

    HPX_CXX_EXPORT template <typename T>
    struct is_shm_bitwise_vector : std::false_type
    {
    };

    template <typename E>
    struct is_shm_bitwise_vector<std::vector<E>> : is_shm_bitwise_scalar<E>
    {
    };

    HPX_CXX_EXPORT template <typename T>
    inline constexpr bool is_shm_bitwise_vector_v =
        is_shm_bitwise_vector<T>::value;

    /// Oversized payloads and occupied slots overflow individually by mailbox.
    HPX_CXX_EXPORT template <typename T>
    inline constexpr bool is_shm_eligible_v =
        is_shm_bitwise_scalar_v<T> || is_shm_bitwise_vector_v<T>;
}    // namespace hpx::collectives::detail::engine
