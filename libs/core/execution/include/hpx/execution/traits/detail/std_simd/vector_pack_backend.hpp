//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/vector_pack_backend.hpp>
#if !defined(__CUDACC__)
#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#endif

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::parallel::traits {

#if !defined(__CUDACC__)
    // the packs of std::simd (std::simd::basic_vec)
    template <typename T>
    struct vector_pack_backend<T,
        std::enable_if_t<detail::is_std_simd_pack_v<T>>>
    {
        using type = hpx::execution::datapar_backend::std_simd_t;
    };
#endif

    // std::simd builds vector_pack_interleave_low with vector_pack_generate
    template <>
    struct is_datapar_backend<hpx::execution::datapar_backend::std_simd_t>
      : std::true_type
    {
    };

    template <>
    struct datapar_backend_traits<hpx::execution::datapar_backend::std_simd_t>
    {
        static constexpr bool has_fast_pack_operations = true;
        static constexpr bool has_fast_interleave = false;
        static constexpr bool has_bitonic_network = true;

        template <typename T>
        static constexpr bool has_packs_of = true;

        template <typename T>
        static constexpr bool loads_value_type = true;

        template <typename T>
        static constexpr bool stores_value_type = true;
    };
}    // namespace hpx::parallel::traits

#endif
