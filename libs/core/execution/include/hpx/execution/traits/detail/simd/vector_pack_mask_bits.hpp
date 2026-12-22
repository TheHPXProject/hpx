//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)

#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <bit>
#endif

namespace hpx::parallel::traits {

    namespace detail {

        // Whether Mask is a simd_mask of the backend: the emulated one
        // (HPX_HAVE_DATAPAR_EMULATION), the one of the SVE library
        // (HPX_HAVE_DATAPAR_SVE), the one for RVV (HPX_HAVE_DATAPAR_RVV) or
        // the one of std::experimental::simd.
        template <typename Mask>
        inline constexpr bool is_simd_mask_v =
#if defined(HPX_HAVE_DATAPAR_EMULATION) || defined(HPX_HAVE_DATAPAR_SVE) ||    \
    defined(HPX_HAVE_DATAPAR_RVV)
            datapar::experimental::is_simd_mask_v<Mask>;
#else
            std::experimental::is_simd_mask_v<Mask>;
#endif

        template <typename Mask>
        HPX_HOST_DEVICE HPX_FORCEINLINE void set_mask_lane(
            Mask& msk, std::size_t const i, bool const value) noexcept
        {
#if defined(HPX_HAVE_DATAPAR_SVE)
            msk.set(static_cast<int>(i), value);
#elif defined(HPX_HAVE_DATAPAR_EMULATION) || defined(HPX_HAVE_DATAPAR_RVV)
            msk.set(i, value);
#else
            msk[i] = value;
#endif
        }

        template <typename Mask>
        HPX_HOST_DEVICE HPX_FORCEINLINE bool get_mask_lane(
            Mask const& msk, std::size_t const i) noexcept
        {
#if defined(HPX_HAVE_DATAPAR_SVE)
            return msk.get(static_cast<int>(i));
#else
            return static_cast<bool>(msk[i]);
#endif
        }
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////
    // The SVE and RVV libraries convert with to_ullong and from_ullong (from the
    // predicates, in newer versions of the SVE library); the other simd_masks
    // have no bitset form: lane by lane.
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::uint64_t vector_pack_mask_to_bits(
        datapar::experimental::simd_mask<T, Abi> const& msk) noexcept
    {
        if constexpr (requires { msk.to_ullong(); })
        {
            return static_cast<std::uint64_t>(msk.to_ullong());
        }
#if !defined(HPX_HAVE_DATAPAR_EMULATION) && !defined(HPX_HAVE_DATAPAR_SVE) &&  \
    !defined(HPX_HAVE_DATAPAR_RVV)
        else if constexpr (sizeof(bool) == 1 && msk.size() <= 64 &&
            std::endian::native == std::endian::little)
        {
            // store the lanes as bytes, then collect the bits of eight bytes
            // at a time with a multiplication
            std::array<bool, 64> lanes{};
            msk.copy_to(lanes.data(), std::experimental::element_aligned);
            std::uint64_t bits = 0;
            for (std::size_t i = 0; i < msk.size(); i += 8)
            {
                std::uint64_t bytes;
                std::memcpy(&bytes, lanes.data() + i, sizeof(bytes));
                bits |= ((bytes * 0x0102040810204080ull) >> 56) << i;
            }
            return bits;
        }
#endif
        else
        {
            std::uint64_t bits = 0;
            for (std::size_t i = 0; i != msk.size(); ++i)
            {
                bits |=
                    static_cast<std::uint64_t>(detail::get_mask_lane(msk, i))
                    << i;
            }
            return bits;
        }
    }

    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(detail::is_simd_mask_v<Mask>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Mask vector_pack_mask_from_bits(
        std::uint64_t const bits) noexcept
    {
        if constexpr (requires { Mask::from_ullong(bits); })
        {
            return Mask::from_ullong(bits);
        }
        else
        {
            Mask msk(false);
            for (std::size_t i = 0; i != msk.size(); ++i)
            {
                detail::set_mask_lane(msk, i, ((bits >> i) & 1) != 0);
            }
            return msk;
        }
    }
}    // namespace hpx::parallel::traits

#endif
