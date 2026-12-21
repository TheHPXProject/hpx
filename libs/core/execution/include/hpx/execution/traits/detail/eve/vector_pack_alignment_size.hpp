//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

#include <eve/eve.hpp>
#include <eve/memory/aligned_ptr.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, eve::width_type Width>
    struct is_vector_pack<eve::wide<T, Width>> : std::true_type
    {
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, eve::width_type Width>
    struct vector_pack_alignment<eve::wide<T, Width>>
    {
        static constexpr std::size_t const value =
            eve::alignment_v<eve::wide<T, Width>>;
    };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename T, eve::width_type Width>
    struct vector_pack_size<eve::wide<T, Width>>
    {
        static constexpr std::size_t const value =
            static_cast<std::size_t>(eve::wide<T, Width>::size());
    };
}    // namespace hpx::parallel::traits

#endif
