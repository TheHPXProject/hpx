//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <eve/module/core.hpp>

namespace hpx::parallel::traits {

    HPX_CXX_CORE_EXPORT template <typename Vector>
    inline constexpr bool vector_pack_compresses_v = is_vector_pack_v<Vector>;

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Mask, typename T>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE T* vector_pack_compress_store(
        Vector const& value, Mask const& mask, T* dest) noexcept
    {
        return eve::compress_store[eve::safe](value, mask, dest);
    }

    HPX_CXX_CORE_EXPORT template <typename Vector, typename Mask, typename T>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE T* vector_pack_compress_store_unsafe(
        Vector const& value, Mask const& mask, T* dest) noexcept
    {
        return eve::compress_store[eve::unsafe](value, mask, dest);
    }
}    // namespace hpx::parallel::traits

#endif
