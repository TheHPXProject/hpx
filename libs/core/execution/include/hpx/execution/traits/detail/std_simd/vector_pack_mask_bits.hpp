//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <bitset>
#include <type_traits>
#endif

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // std::simd's masks convert to and from unsigned integers and bitsets.
    HPX_CXX_CORE_EXPORT template <std::size_t Bytes, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::uint64_t vector_pack_mask_to_bits(
        std::simd::basic_mask<Bytes, Abi> const& msk) noexcept
    {
        if constexpr (requires { msk.to_ullong(); })
        {
            return static_cast<std::uint64_t>(msk.to_ullong());
        }
        else
        {
            std::uint64_t bits = 0;
            for (int i = 0; i != msk.size(); ++i)
            {
                bits |= static_cast<std::uint64_t>(static_cast<bool>(msk[i]))
                    << i;
            }
            return bits;
        }
    }

    HPX_CXX_CORE_EXPORT template <std::size_t Bytes, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE void vector_pack_mask_store_bools(
        std::simd::basic_mask<Bytes, Abi> const& msk, bool* flags) noexcept
    {
        detail::store_bits_as_bools<static_cast<std::size_t>(
            std::simd::basic_mask<Bytes, Abi>::size())>(
            vector_pack_mask_to_bits(msk), flags);
    }

    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(detail::is_std_simd_mask_v<Mask>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Mask vector_pack_mask_from_bits(
        std::uint64_t const bits) noexcept
    {
        constexpr auto size = static_cast<std::size_t>(Mask::size());
        if constexpr (std::is_constructible_v<Mask, std::bitset<size>>)
        {
            return Mask(std::bitset<size>(bits));
        }
        else
        {
            // the generator constructor: lane i is bit i
            return Mask([bits](auto i) noexcept {
                return ((bits >> static_cast<int>(i)) & 1) != 0;
            });
        }
    }
}    // namespace hpx::parallel::traits

#endif
