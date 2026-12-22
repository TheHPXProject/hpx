//  Copyright (c) 2026 TheHPXProject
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

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // eve::scan shifts the pack log2(size) times (slide_right with the
    // identity shifted in) and combines; on x86 it shifts within the 128 bit
    // halves first
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Op>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_inclusive_scan(
        Vector v, Op op, typename Vector::value_type identity) noexcept
    {
        return eve::scan(v, op, Vector(identity));
    }

    HPX_CXX_CORE_EXPORT template <typename Vector, typename Op>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_exclusive_scan(
        Vector v, Op op, typename Vector::value_type identity) noexcept
    {
        // the identity in lane 0, then the lanes of v but the last
        Vector const fill(identity);
        return eve::scan(eve::slide_right(fill, v, eve::index<1>), op, fill);
    }

    // eve::broadcast_lane copies one lane of a pack into all of its lanes
    // (a single shuffle)
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_broadcast_last(
        Vector v) noexcept
    {
        return eve::broadcast_lane(
            v, eve::index<vector_pack_size_v<Vector> - 1>);
    }
}    // namespace hpx::parallel::traits

#endif
