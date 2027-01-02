//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)

#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>

namespace hpx::parallel::traits {

    ////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto choose(
        detail::ts_simd::simd_mask<T, Abi> msk,
        detail::ts_simd::simd<T, Abi> v_true,
        detail::ts_simd::simd<T, Abi> v_false) noexcept
    {
        return detail::ts_simd::choose(msk, v_true, v_false);
    }

    ////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE void mask_assign(
        detail::ts_simd::simd_mask<T, Abi> msk,
        detail::ts_simd::simd<T, Abi>& v,
        detail::ts_simd::simd<T, Abi> val) noexcept
    {
        detail::ts_simd::mask_assign(msk, v, val);
    }
}    // namespace hpx::parallel::traits

#endif
