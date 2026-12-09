//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>

namespace hpx::parallel::traits {

    ////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto choose(
        typename std::simd::basic_vec<T, Abi>::mask_type const& msk,
        std::simd::basic_vec<T, Abi> const& v_true,
        std::simd::basic_vec<T, Abi> const& v_false) noexcept
    {
        return std::simd::select(msk, v_true, v_false);
    }

    ////////////////////////////////////////////////////////////////////
    // std::simd has no where expressions
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE void mask_assign(
        typename std::simd::basic_vec<T, Abi>::mask_type const& msk,
        std::simd::basic_vec<T, Abi>& v,
        std::simd::basic_vec<T, Abi> const& val) noexcept
    {
        v = std::simd::select(msk, val, v);
    }
}    // namespace hpx::parallel::traits

#endif
