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

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // reduce_min_index requires a set lane
    HPX_CXX_CORE_EXPORT template <std::size_t Bytes, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE int find_first_of(
        std::simd::basic_mask<Bytes, Abi> const& msk) noexcept
    {
        if (std::simd::any_of(msk))
        {
            return static_cast<int>(std::simd::reduce_min_index(msk));
        }
        return -1;
    }

    // the position of the first false element of the mask, -1 if there is
    // none
    HPX_CXX_CORE_EXPORT template <std::size_t Bytes, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE int find_first_not_of(
        std::simd::basic_mask<Bytes, Abi> const& msk) noexcept
    {
        if (!std::simd::all_of(msk))
        {
            return static_cast<int>(std::simd::reduce_min_index(!msk));
        }
        return -1;
    }

    // whether the lane index of the mask is true
    HPX_CXX_CORE_EXPORT template <std::size_t Bytes, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE bool test_lane(
        std::simd::basic_mask<Bytes, Abi> const& msk,
        std::size_t index) noexcept
    {
        return msk[static_cast<int>(index)];
    }
}    // namespace hpx::parallel::traits

#endif
