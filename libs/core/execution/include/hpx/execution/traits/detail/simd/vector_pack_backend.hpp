//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)

#include <hpx/execution/traits/vector_pack_backend.hpp>
#if !defined(__CUDACC__)
#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>
#endif

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::parallel::traits {

    // The providers of std::experimental::simd's interface, each with its own
    // packs, tag and capabilities: the emulation, the SVE library, the RVV
    // library and libstdc++.
#if defined(HPX_HAVE_DATAPAR_EMULATION)
    // the emulation runs each pack operation as a loop over the lanes
#if !defined(__CUDACC__)
    template <typename T, typename Abi>
    struct vector_pack_backend<hpx::datapar::emulate::simd<T, Abi>>
    {
        using type = hpx::execution::datapar_backend::emulate_t;
    };
#endif

    template <>
    struct is_datapar_backend<hpx::execution::datapar_backend::emulate_t>
      : std::true_type
    {
    };

    template <>
    struct datapar_backend_traits<hpx::execution::datapar_backend::emulate_t>
    {
        static constexpr bool has_fast_pack_operations = false;
        static constexpr bool has_fast_interleave = true;
        static constexpr bool has_bitonic_network = true;

        template <typename T>
        static constexpr bool has_packs_of = true;

        template <typename T>
        static constexpr bool loads_value_type = true;

        template <typename T>
        static constexpr bool stores_value_type = true;
    };
#endif

#if defined(HPX_HAVE_DATAPAR_SVE)
    // SVE has no vector_pack_generate, which the bitonic networks use, and
    // packs of the fixed width integers only (not of char, long long, ...)
#if !defined(__CUDACC__)
    template <typename T, typename Abi>
    struct vector_pack_backend<hpx::datapar::sve::simd<T, Abi>>
    {
        using type = hpx::execution::datapar_backend::sve_t;
    };
#endif

    template <>
    struct is_datapar_backend<hpx::execution::datapar_backend::sve_t>
      : std::true_type
    {
    };

    template <>
    struct datapar_backend_traits<hpx::execution::datapar_backend::sve_t>
    {
        static constexpr bool has_fast_pack_operations = true;
        static constexpr bool has_fast_interleave = true;
        static constexpr bool has_bitonic_network = false;

        template <typename T>
        static constexpr bool has_packs_of =
            !std::is_integral_v<T> || detail::is_fixed_width_integer_v<T>;

        template <typename T>
        static constexpr bool loads_value_type = has_packs_of<T>;

        template <typename T>
        static constexpr bool stores_value_type = has_packs_of<T>;
    };
#endif

#if defined(HPX_HAVE_DATAPAR_RVV)
#if !defined(__CUDACC__)
    template <typename T, typename Abi>
    struct vector_pack_backend<hpx::datapar::rvv::simd<T, Abi>>
    {
        using type = hpx::execution::datapar_backend::rvv_t;
    };
#endif

    template <>
    struct is_datapar_backend<hpx::execution::datapar_backend::rvv_t>
      : std::true_type
    {
    };

    template <>
    struct datapar_backend_traits<hpx::execution::datapar_backend::rvv_t>
    {
        static constexpr bool has_fast_pack_operations = true;
        static constexpr bool has_fast_interleave = true;
        static constexpr bool has_bitonic_network = true;

        template <typename T>
        static constexpr bool has_packs_of = true;

        template <typename T>
        static constexpr bool loads_value_type = true;

        template <typename T>
        static constexpr bool stores_value_type = true;
    };
#endif

#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
    // libstdc++ builds vector_pack_interleave_low with vector_pack_generate
#if !defined(__CUDACC__)
    template <typename T, typename Abi>
    struct vector_pack_backend<hpx::datapar::std_experimental::simd<T, Abi>>
    {
        using type = hpx::execution::datapar_backend::std_experimental_simd_t;
    };
#endif

    template <>
    struct is_datapar_backend<
        hpx::execution::datapar_backend::std_experimental_simd_t>
      : std::true_type
    {
    };

    template <>
    struct datapar_backend_traits<
        hpx::execution::datapar_backend::std_experimental_simd_t>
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
#endif
}    // namespace hpx::parallel::traits

#endif
