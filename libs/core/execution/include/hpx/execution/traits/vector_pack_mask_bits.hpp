//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file
/// The lanes of a mask as the bits of an integer and back:
/// vector_pack_mask_to_bits(msk) returns an integer whose bit i is set if
/// lane i of msk is true, vector_pack_mask_from_bits<Mask>(bits) the mask
/// whose lane i is true if bit i of bits is set (masks of up to 64 lanes;
/// the bits above the last lane are 0, and are ignored).
/// vector_pack_mask_store_bools(msk, flags) stores lane i of msk to flags[i].

#pragma once

#include <hpx/config.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <bit>
#include <concepts>
#include <utility>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    /// The lane of the scalar mask \a value as bit 0.
    HPX_CXX_CORE_EXPORT HPX_HOST_DEVICE HPX_FORCEINLINE constexpr std::uint64_t
    vector_pack_mask_to_bits(bool const value) noexcept
    {
        return value ? 1 : 0;
    }

    /// The scalar mask that is true if bit 0 of \a bits is set.
    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(std::same_as<Mask, bool>)
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr bool vector_pack_mask_from_bits(
        std::uint64_t const bits) noexcept
    {
        return (bits & 1) != 0;
    }

    /// The scalar mask \a value as one flag.
    HPX_CXX_CORE_EXPORT HPX_HOST_DEVICE HPX_FORCEINLINE constexpr void
    vector_pack_mask_store_bools(bool const value, bool* flags) noexcept
    {
        *flags = value;
    }

    namespace detail {

        // Whether eight flags are the bytes of an integer, the first one the
        // lowest.
        inline constexpr bool bools_are_bytes_v =
            sizeof(bool) == 1 && std::endian::native == std::endian::little;

        // Stores the lowest Lanes bits as flags, for the backends that can't
        // store a mask as bytes.
        template <std::size_t Lanes>
        HPX_HOST_DEVICE HPX_FORCEINLINE void store_bits_as_bools(
            std::uint64_t const bits, bool* flags) noexcept
        {
            if constexpr (bools_are_bytes_v && Lanes % 8 == 0)
            {
                auto const store8 = [](std::uint64_t const b, bool* dest) {
                    // byte i keeps bit i of the bits copied into all bytes,
                    // then becomes 0 or 1
                    std::uint64_t const lanes =
                        ((b & 0xff) * 0x0101010101010101) & 0x8040201008040201;
                    std::uint64_t const bytes =
                        ((lanes + 0x7f7f7f7f7f7f7f7f) >> 7) &
                        0x0101010101010101;
                    std::memcpy(dest, &bytes, 8);
                };
                [&]<std::size_t... G>(std::index_sequence<G...>) {
                    (store8(bits >> (8 * G), flags + 8 * G), ...);
                }(std::make_index_sequence<Lanes / 8>());
            }
            else
            {
                std::generate_n(flags, Lanes, [b = bits]() mutable {
                    bool const flag = (b & 1) != 0;
                    b >>= 1;
                    return flag;
                });
            }
        }
    }    // namespace detail
}    // namespace hpx::parallel::traits

#if defined(HPX_HAVE_DATAPAR)

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_mask_bits.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_mask_bits.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_mask_bits.hpp>

#endif
