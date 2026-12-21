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

#pragma once

#include <hpx/config.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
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
}    // namespace hpx::parallel::traits

#if defined(HPX_HAVE_DATAPAR)

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_mask_bits.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_mask_bits.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_mask_bits.hpp>

#endif
