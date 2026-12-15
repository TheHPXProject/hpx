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
    // Every basic_vec<T, Abi> is a pack: vec<T> and vec<T, N> are aliases of
    // it.
    template <typename T, typename Abi>
    struct is_vector_pack<std::simd::basic_vec<T, Abi>> : std::true_type
    {
    };

    template <typename T>
    struct is_vector_pack<T> : std::false_type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, typename Abi>
    struct is_scalar_vector_pack<std::simd::basic_vec<T, Abi>> : std::false_type
    {
    };

    template <typename T>
    struct is_scalar_vector_pack<T> : std::true_type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Enable>
    struct vector_pack_alignment
    {
        static constexpr std::size_t value = sizeof(T);
    };

    template <typename T, typename Abi>
    struct vector_pack_alignment<std::simd::basic_vec<T, Abi>>
    {
        static constexpr std::size_t value =
            std::simd::alignment_v<std::simd::basic_vec<T, Abi>>;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, typename Enable>
    struct vector_pack_size
    {
        static constexpr std::size_t value = 1;
    };

    template <typename T, typename Abi>
    struct vector_pack_size<std::simd::basic_vec<T, Abi>>
    {
        static constexpr std::size_t value =
            static_cast<std::size_t>(std::simd::basic_vec<T, Abi>::size());
    };
}    // namespace hpx::parallel::traits

#endif
