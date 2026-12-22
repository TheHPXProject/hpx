//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)

#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <type_traits>
#endif

namespace hpx::parallel::traits {

    namespace detail {

        template <typename Pack>
        HPX_HOST_DEVICE HPX_FORCEINLINE auto ts_compress_lane(
            Pack const& pack, std::size_t i) noexcept
        {
            if constexpr (requires { pack.get(i); })
            {
                return pack.get(i);
            }
            else
            {
                return pack[i];
            }
        }
    }    // namespace detail

    namespace detail {

        // SVE moves the selected lanes to the beginning of the pack:
        // compress(value, mask) of the SVE library for all element sizes,
        // compact(mask, value) of older versions for 4 and 8 byte elements
        // (svcompact)
        template <typename Vector, typename Mask>
        inline constexpr bool has_sve_compress_v =
#if defined(HPX_HAVE_DATAPAR_SVE)
            requires(Vector const& value, Mask const& mask) {
                compress(value, mask);
            };
#else
            false;
#endif

        template <typename Vector, typename Mask>
        inline constexpr bool has_sve_compact_v =
#if defined(HPX_HAVE_DATAPAR_SVE)
            sizeof(typename Vector::value_type) >= 4;
#else
            false;
#endif

        template <typename Vector, typename Mask>
        HPX_HOST_DEVICE HPX_FORCEINLINE Vector sve_compress(
            Vector const& value, Mask const& mask) noexcept
        {
            if constexpr (has_sve_compress_v<Vector, Mask>)
            {
                return compress(value, mask);
            }
            else
            {
                return compact(mask, value);
            }
        }
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename Vector>
    inline constexpr bool vector_pack_compresses_v = false;

#if defined(HPX_HAVE_DATAPAR_SVE)
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector> && vector_pack_size_v<Vector> != 1)
    inline constexpr bool vector_pack_compresses_v<Vector> =
        detail::has_sve_compress_v<Vector, typename Vector::mask_type> ||
        detail::has_sve_compact_v<Vector, typename Vector::mask_type>;
#elif defined(HPX_HAVE_DATAPAR_RVV)
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    inline constexpr bool vector_pack_compresses_v<Vector> = true;
#endif

    // SVE and RVV compress the pack (see above), the other backends have no
    // pack operation for this; they store the lanes one at a time.
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Mask, typename T>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE T* vector_pack_compress_store(
        Vector const& value, Mask const& mask, T* dest) noexcept
    {
#if defined(HPX_HAVE_DATAPAR_SVE)
        if constexpr (std::is_same_v<T, typename Vector::value_type> &&
            (detail::has_sve_compress_v<Vector, Mask> ||
                detail::has_sve_compact_v<Vector, Mask>) )
        {
            // (the compressed pack goes through a buffer, dest may not have
            // room for all lanes)
            std::array<T, vector_pack_size_v<Vector>> buffer;
            detail::sve_compress(value, mask)
                .copy_to(buffer.data(), detail::ts_simd::element_aligned);
            return std::copy_n(
                buffer.data(), static_cast<std::size_t>(mask.popcount()), dest);
        }
        else
#elif defined(HPX_HAVE_DATAPAR_RVV)
        if constexpr (std::is_same_v<T, typename Vector::value_type>)
        {
            // (only the selected lanes are stored)
            return dest + compress_store(value, mask, dest);
        }
        else
#endif
        {
            for (std::size_t i = 0; i != vector_pack_size_v<Vector>; ++i)
            {
                if (static_cast<bool>(detail::ts_compress_lane(mask, i)))
                {
                    *dest++ =
                        static_cast<T>(detail::ts_compress_lane(value, i));
                }
            }
            return dest;
        }
    }

    // (without branches: each lane is written, the next one overwrites it
    // unless the mask selects it)
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Mask, typename T>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE T* vector_pack_compress_store_unsafe(
        Vector const& value, Mask const& mask, T* dest) noexcept
    {
#if defined(HPX_HAVE_DATAPAR_SVE)
        if constexpr (std::is_same_v<T, typename Vector::value_type> &&
            (detail::has_sve_compress_v<Vector, Mask> ||
                detail::has_sve_compact_v<Vector, Mask>) )
        {
            detail::sve_compress(value, mask)
                .copy_to(dest, detail::ts_simd::element_aligned);
            return dest + mask.popcount();
        }
        else
#elif defined(HPX_HAVE_DATAPAR_RVV)
        if constexpr (std::is_same_v<T, typename Vector::value_type>)
        {
            return vector_pack_compress_store(value, mask, dest);
        }
        else
#endif
        {
            for (std::size_t i = 0; i != vector_pack_size_v<Vector>; ++i)
            {
                *dest = static_cast<T>(detail::ts_compress_lane(value, i));
                dest += static_cast<bool>(detail::ts_compress_lane(mask, i)) ?
                    1 :
                    0;
            }
            return dest;
        }
    }
}    // namespace hpx::parallel::traits

#endif
