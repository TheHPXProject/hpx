//  Copyright (c) 2021 Srinivas Yadav
//  Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)

#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        template <typename T, std::size_t N, typename Abi>
        struct ts_vector_pack_type
        {
#if !defined(HPX_HAVE_DATAPAR_SVE)
            static_assert(N <= detail::ts_simd::max_fixed_size<T>);
#endif

            using type = detail::ts_simd::fixed_size_simd<T, N>;
        };

        template <typename T, typename Abi>
        struct ts_vector_pack_type<T, 0, Abi>
        {
            using abi_type = std::conditional_t<std::is_void_v<Abi>,
                detail::ts_simd::native<T>, Abi>;

            using type = detail::ts_simd::simd<T, abi_type>;
        };

        template <typename T, typename Abi>
        struct ts_vector_pack_type<T, 1, Abi>
        {
            using type = T;
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // the packs of each provider of std::experimental::simd's interface
#if defined(HPX_HAVE_DATAPAR_EMULATION)
    template <typename T, std::size_t N, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::emulate_t,
        T, N, Abi> : detail::ts_vector_pack_type<T, N, Abi>
    {
    };
#endif

#if defined(HPX_HAVE_DATAPAR_SVE)
    template <typename T, std::size_t N, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::sve_t, T,
        N, Abi> : detail::ts_vector_pack_type<T, N, Abi>
    {
    };
#endif

#if defined(HPX_HAVE_DATAPAR_RVV)
    template <typename T, std::size_t N, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::rvv_t, T,
        N, Abi> : detail::ts_vector_pack_type<T, N, Abi>
    {
    };
#endif

#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
    template <typename T, std::size_t N, typename Abi>
    struct backend_vector_pack_type<
        hpx::execution::datapar_backend::std_experimental_simd_t, T, N, Abi>
      : detail::ts_vector_pack_type<T, N, Abi>
    {
    };
#endif

    ////////////////////////////////////////////////////////////////////
    template <typename T>
    struct vector_pack_mask_type<T,
        std::enable_if_t<detail::ts_simd::is_simd_v<T>>>
    {
        using type = typename T::mask_type;
    };
}    // namespace hpx::parallel::traits

#endif
