//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)
#include <cstddef>

#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::size_t all_of(
        detail::ts_simd::simd_mask<T, Abi> msk) noexcept
    {
        return detail::ts_simd::all_of(msk);
    }

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::size_t any_of(
        detail::ts_simd::simd_mask<T, Abi> msk) noexcept
    {
        return detail::ts_simd::any_of(msk);
    }

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Abi>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::size_t none_of(
        detail::ts_simd::simd_mask<T, Abi> msk) noexcept
    {
        return detail::ts_simd::none_of(msk);
    }
}    // namespace hpx::parallel::traits

#endif
