//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>

#include <eve/eve.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////////
    template <typename T, std::size_t N, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::eve_t, T,
        N, Abi>
    {
        using type = eve::wide<T, static_cast<eve::width_type>(N)>;
    };

    // Abi, if given, is a width type (eve::lanes_t<N> or another
    // integral constant)
    template <typename T, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::eve_t, T,
        0, Abi>
    {
        using type = eve::wide<T, static_cast<eve::width_type>(Abi::value)>;
    };

    template <typename T>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::eve_t, T,
        0, void>
    {
        using type = eve::wide<T>;
    };

    template <typename T, typename Abi>
    struct backend_vector_pack_type<hpx::execution::datapar_backend::eve_t, T,
        1, Abi>
    {
        using type = T;
    };

    ////////////////////////////////////////////////////////////////////
    template <typename T>
    struct vector_pack_mask_type<T,
        typename std::enable_if_t<eve::is_simd_value<T>{}>>
    {
        using type = eve::logical<T>;
    };
}    // namespace hpx::parallel::traits

#endif
