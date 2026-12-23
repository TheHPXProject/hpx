//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>

#include <cstddef>

#include <eve/module/core.hpp>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(detail::is_eve_mask_v<Mask>)
    HPX_HOST_DEVICE HPX_FORCEINLINE int find_first_of(Mask msk) noexcept
    {
        auto tmp = eve::first_true(msk);
        if (tmp.has_value())
        {
            return static_cast<int>(tmp.value());
        }
        return -1;
    }

    // The first false lane, found in the bits of the mask: negating the mask
    // itself takes a vector constant of all ones per call, the bits only an
    // integer operation.
    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(detail::is_eve_mask_v<Mask>)
    HPX_HOST_DEVICE HPX_FORCEINLINE int find_first_not_of(
        Mask const& msk) noexcept
    {
        if constexpr (eve::logical_simd_value<Mask>)
        {
            auto tmp = eve::first_true(~eve::top_bits<Mask>(msk));
            if (tmp.has_value())
            {
                return static_cast<int>(tmp.value());
            }
            return -1;
        }
        else
        {
            return find_first_of(!msk);
        }
    }

    // whether the lane index of the mask is true
    HPX_CXX_CORE_EXPORT template <typename Mask>
        requires(eve::logical_simd_value<Mask>)
    HPX_HOST_DEVICE HPX_FORCEINLINE bool test_lane(
        Mask const& msk, std::size_t index) noexcept
    {
        return msk.get(index);
    }
}    // namespace hpx::parallel::traits

#endif
