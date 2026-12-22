//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>

namespace hpx::parallel::traits {

    HPX_CXX_CORE_EXPORT template <typename Vector>
    inline constexpr bool vector_pack_compresses_v = false;

    ///////////////////////////////////////////////////////////////////////
    // std::simd has no operation for this: the lanes are stored one at a
    // time.
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Mask, typename T>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE T* vector_pack_compress_store(
        Vector const& value, Mask const& mask, T* dest) noexcept
    {
        for (std::size_t i = 0; i != vector_pack_size_v<Vector>; ++i)
        {
            if (static_cast<bool>(mask[static_cast<int>(i)]))
            {
                *dest++ = static_cast<T>(value[static_cast<int>(i)]);
            }
        }
        return dest;
    }

    // (without branches: each lane is written, the next one overwrites it
    // unless the mask selects it)
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Mask, typename T>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE T* vector_pack_compress_store_unsafe(
        Vector const& value, Mask const& mask, T* dest) noexcept
    {
        for (std::size_t i = 0; i != vector_pack_size_v<Vector>; ++i)
        {
            *dest = static_cast<T>(value[static_cast<int>(i)]);
            dest += static_cast<bool>(mask[static_cast<int>(i)]) ? 1 : 0;
        }
        return dest;
    }
}    // namespace hpx::parallel::traits

#endif
