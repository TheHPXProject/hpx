//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/detail/eve/vector_pack_backend.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>
#include <hpx/execution/traits/vector_pack_compress.hpp>

#include <eve/module/core.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#endif

namespace hpx::parallel::traits {

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_eve_pack_v<Vector>)
    inline constexpr bool vector_pack_compresses_v<Vector> = true;

    ///////////////////////////////////////////////////////////////////////
    namespace detail {

        // The selected lanes of a pack of integers EVE doesn't store (see
        // eve_stores_v), moved to the front, and their number. EVE does this
        // with the fixed width integer of the same size.
        template <typename V>
        struct eve_compressed_lanes
        {
            using value_type = V::value_type;
            using integer =
                std::conditional_t<sizeof(value_type) == 8, std::int64_t,
                    std::conditional_t<sizeof(value_type) == 4, std::int32_t,
                        std::conditional_t<sizeof(value_type) == 2,
                            std::int16_t, std::int8_t>>>;
            using pack = eve::wide<integer, V::size()>;

            template <typename Mask>
            HPX_FORCEINLINE eve_compressed_lanes(
                V const& value, Mask const& mask) noexcept
            {
                integer* const end = eve::compress_store[eve::unsafe](
                    eve::bit_cast(value, eve::as<pack>()),
                    eve::bit_cast(mask, eve::as<eve::logical<pack>>()),
                    lanes.data());
                count = static_cast<std::size_t>(end - lanes.data());
            }

            std::array<integer, V::size()> lanes;
            std::size_t count;
        };
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename Vector, typename Mask, typename T>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE T* vector_pack_compress_store(
        Vector const& value, Mask const& mask, T* dest) noexcept
    {
        if constexpr (detail::eve_stores_v<Vector>)
        {
            return eve::compress_store[eve::safe](value, mask, dest);
        }
        else
        {
            detail::eve_compressed_lanes<Vector> const selected(value, mask);
            std::memcpy(
                dest, selected.lanes.data(), selected.count * sizeof(T));
            return dest + selected.count;
        }
    }

    HPX_CXX_CORE_EXPORT template <typename Vector, typename Mask, typename T>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE T* vector_pack_compress_store_unsafe(
        Vector const& value, Mask const& mask, T* dest) noexcept
    {
        if constexpr (detail::eve_stores_v<Vector>)
        {
            return eve::compress_store[eve::unsafe](value, mask, dest);
        }
        else
        {
            // (may write all lanes)
            detail::eve_compressed_lanes<Vector> const selected(value, mask);
            std::memcpy(dest, selected.lanes.data(), sizeof(selected.lanes));
            return dest + selected.count;
        }
    }
}    // namespace hpx::parallel::traits

#endif
