//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EVE)

#include <hpx/execution/traits/detail/eve/vector_pack_simd.hpp>
#include <hpx/modules/functional.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

#include <eve/wide.hpp>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // EVE multiplies 64 bit integers lane by lane in packs of less than 512
    // bits.
    HPX_CXX_CORE_EXPORT template <typename T, eve::width_type Width>
        requires(std::is_integral_v<T> && sizeof(T) == 8)
    struct vector_pack_has_fast_operation<eve::wide<T, Width>,
        hpx::traits::binary_operation::multiplies>
      : std::bool_constant<(sizeof(eve::wide<T, Width>) >= 64)>
    {
    };
}    // namespace hpx::parallel::traits

#endif
