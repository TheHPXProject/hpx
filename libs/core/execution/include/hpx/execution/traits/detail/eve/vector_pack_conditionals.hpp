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

namespace hpx::parallel::traits {

    ////////////////////////////////////////////////////////////////////
    // The mask's element type may differ from the pack's: EVE translates
    // some element types (for instance plain char to std::int8_t or
    // std::uint8_t), and comparing their packs gives a mask of the
    // translated type. Only the number of lanes has to match.
    HPX_CXX_CORE_EXPORT template <typename U, typename T, eve::width_type Width>
    HPX_HOST_DEVICE HPX_FORCEINLINE eve::wide<T, Width> choose(
        eve::logical<eve::wide<U, Width>> const& msk,
        eve::wide<T, Width> const& v_true,
        eve::wide<T, Width> const& v_false) noexcept
    {
        return eve::if_else(msk, v_true, v_false);
    }

    ////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename U, typename T, eve::width_type Width>
    HPX_HOST_DEVICE HPX_FORCEINLINE void mask_assign(
        eve::logical<eve::wide<U, Width>> const& msk, eve::wide<T, Width>& v,
        eve::wide<T, Width> const& val) noexcept
    {
        v = eve::if_else(msk, val, v);
    }
}    // namespace hpx::parallel::traits

#endif
