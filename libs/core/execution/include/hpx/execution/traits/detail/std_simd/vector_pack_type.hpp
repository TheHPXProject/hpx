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
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, std::size_t N, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::std_simd_t,
        T, N, Abi>
    {
        static_assert(N <= datapar::std_simd::max_fixed_size<T>);

        using type = datapar::std_simd::fixed_size_simd<T, N>;
    };

    template <typename T, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::std_simd_t,
        T, 0, Abi>
    {
        using abi_type = std::conditional_t<std::is_void_v<Abi>,
            datapar::std_simd::native<T>, Abi>;

        using type = std::simd::basic_vec<T, abi_type>;
    };

    template <typename T, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::std_simd_t,
        T, 1, Abi>
    {
        using type = T;
    };

    ////////////////////////////////////////////////////////////////////
    template <typename T>
    struct vector_pack_mask_type<T,
        std::enable_if_t<datapar::std_simd::is_simd_v<T>>>
    {
        using type = T::mask_type;
    };
}    // namespace hpx::parallel::traits

#endif
