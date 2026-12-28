//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

#include <eve/module/core.hpp>

namespace hpx::parallel::traits {

    namespace detail {

        // Whether eve::top_bits of the mask type holds one bit per lane and
        // fits into 64 bits, so that its as_int() is the bits of the lanes
        // (one instruction on most targets, see eve::top_bits::is_cheap). Its
        // storage need not be an integer: with AVX-512 it is the k register.
        template <typename Mask>
        inline constexpr bool eve_top_bits_are_lanes_v =
            eve::top_bits<Mask>::bits_per_element == 1 &&
            eve::top_bits<Mask>::static_bits_size <= 64;

        // the element type and the number of lanes of a mask
        template <typename Mask>
        struct eve_mask_traits;

        template <typename T, eve::width_type N>
        struct eve_mask_traits<eve::logical<eve::wide<T, N>>>
        {
            using value_type = T;
            static constexpr eve::width_type lanes = N;
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(eve::logical_simd_value<Mask>)
    HPX_HOST_DEVICE HPX_FORCEINLINE std::uint64_t vector_pack_mask_to_bits(
        Mask const& msk) noexcept
    {
        if constexpr (detail::eve_top_bits_are_lanes_v<Mask>)
        {
            return static_cast<std::uint64_t>(
                eve::top_bits<Mask>(msk).as_int());
        }
        else
        {
            std::uint64_t bits = 0;
            for (std::size_t i = 0; i != Mask::size(); ++i)
            {
                bits |= static_cast<std::uint64_t>(msk.get(i)) << i;
            }
            return bits;
        }
    }

    // The mask narrowed to one byte per lane, which takes a few instructions
    // whatever the element type.
    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(eve::logical_simd_value<Mask>)
    HPX_HOST_DEVICE HPX_FORCEINLINE void vector_pack_mask_store_bools(
        Mask const& msk, bool* flags) noexcept
    {
        if constexpr (sizeof(bool) == 1)
        {
            using bytes =
                eve::wide<std::uint8_t, detail::eve_mask_traits<Mask>::lanes>;
            auto const narrow =
                eve::convert(msk, eve::as<eve::logical<std::uint8_t>>());
            eve::store(eve::if_else(narrow, bytes(1), bytes(0)),
                reinterpret_cast<std::uint8_t*>(flags));
        }
        else
        {
            detail::store_bits_as_bools<Mask::size()>(
                vector_pack_mask_to_bits(msk), flags);
        }
    }

    // (EVE has no public operation for this: where the lanes have at least
    // as many bits as there are lanes, lane i of the mask is bit i of the
    // bits, put into all lanes, and-ed with 1 << i; otherwise lane by lane)
    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(eve::logical_simd_value<Mask>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Mask vector_pack_mask_from_bits(
        std::uint64_t const bits) noexcept
    {
        using mask_traits = detail::eve_mask_traits<Mask>;
        using value_type = typename mask_traits::value_type;
        using bits_type = std::make_unsigned_t<eve::as_integer_t<value_type>>;
        constexpr auto lanes = mask_traits::lanes;

        if constexpr (static_cast<std::size_t>(lanes) <= 8 * sizeof(bits_type))
        {
            using bits_pack = eve::wide<bits_type, lanes>;
            bits_pack const lane_bits([](auto const i, auto) {
                return static_cast<bits_type>(bits_type(1) << i);
            });
            auto const msk = (bits_pack(static_cast<bits_type>(bits)) &
                                 lane_bits) != bits_pack(0);
            return eve::convert(msk, eve::as<eve::logical<value_type>>());
        }
        else
        {
            return Mask(
                [bits](auto const i, auto) { return ((bits >> i) & 1) != 0; });
        }
    }
}    // namespace hpx::parallel::traits

#endif
