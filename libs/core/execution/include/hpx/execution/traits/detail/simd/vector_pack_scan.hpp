//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD) &&                             \
    !defined(HPX_HAVE_DATAPAR_SVE)

// std::experimental::simd, the emulation and RVV build the shifts with
// vector_pack_generate
#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/detail/vector_pack_scan_shifts.hpp>

namespace hpx::parallel::traits::detail {

    template <typename Vector>
        requires(is_ts_simd_pack_v<Vector>)
    inline constexpr bool vector_pack_scans_by_shifts_v<Vector> = true;
}    // namespace hpx::parallel::traits::detail

#elif defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)

#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    // the SVE library's inclusive_scan with the identity of op (v0.1.2 or
    // newer): log2(size) steps of one svext (which moves in lanes of the
    // identity) and one op
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Op>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_inclusive_scan(
        Vector v, Op op, typename Vector::value_type identity) noexcept
    {
        return hpx::datapar::experimental::inclusive_scan(v, op, identity);
    }

    // the library's exclusive_scan inserts the identity as lane 0 (svinsr)
    // and scans that
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Op>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_exclusive_scan(
        Vector v, Op op, typename Vector::value_type identity) noexcept
    {
        return hpx::datapar::experimental::exclusive_scan(
            v, op, identity, identity);
    }

    // svdup_lane, without a scalar register in between
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_broadcast_last(
        Vector v) noexcept
    {
        return hpx::datapar::experimental::broadcast_lane(
            v, vector_pack_size_v<Vector> - 1);
    }
}    // namespace hpx::parallel::traits

#endif
