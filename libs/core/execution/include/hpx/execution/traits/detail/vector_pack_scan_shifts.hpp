//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The prefixes of vector_pack_scan.hpp for the backends without a scan of
// their own (std::experimental::simd, std::simd, the emulation): log2(size)
// steps, each combining the pack with itself shifted up by 1, 2, 4, ...
// lanes. The shifts are built with vector_pack_generate (the generator
// constructor), which the compilers turn into shuffles.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

#include <hpx/execution/traits/vector_pack_alignment_size.hpp>
#include <hpx/execution/traits/vector_pack_get_set.hpp>
#include <hpx/execution/traits/vector_pack_permute.hpp>

#include <cstddef>

namespace hpx::parallel::traits::detail {

    // Whether the packs of type Vector are scanned with these shifts: the
    // backends without a scan of their own specialize this for their packs
    // (more than one backend may be configured).
    template <typename Vector>
    inline constexpr bool vector_pack_scans_by_shifts_v = false;

    // lane i holds v[i - Shift], the lanes below Shift hold fill
    template <std::size_t Shift, typename Vector>
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_slide_up(
        Vector v, typename Vector::value_type fill) noexcept
    {
        using value_type = typename Vector::value_type;
        return vector_pack_generate<Vector>([&](auto i) -> value_type {
            constexpr std::size_t lane = decltype(i)::value;
            if constexpr (lane < Shift)
            {
                return fill;
            }
            else
            {
                return static_cast<value_type>(get(v, lane - Shift));
            }
        });
    }

    // the earlier lanes are op's left operand, as in the scalar loop
    template <std::size_t Shift, typename Vector, typename Op>
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_scan_steps(
        Vector v, Op& op, typename Vector::value_type identity) noexcept
    {
        if constexpr (Shift >= vector_pack_size_v<Vector>)
        {
            return v;
        }
        else
        {
            return vector_pack_scan_steps<2 * Shift>(
                Vector(op(vector_pack_slide_up<Shift>(v, identity), v)), op,
                identity);
        }
    }
}    // namespace hpx::parallel::traits::detail

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Op>
        requires(detail::vector_pack_scans_by_shifts_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_inclusive_scan(
        Vector v, Op op, typename Vector::value_type identity) noexcept
    {
        return detail::vector_pack_scan_steps<1>(v, op, identity);
    }

    HPX_CXX_CORE_EXPORT template <typename Vector, typename Op>
        requires(detail::vector_pack_scans_by_shifts_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_exclusive_scan(
        Vector v, Op op, typename Vector::value_type identity) noexcept
    {
        return detail::vector_pack_scan_steps<1>(
            detail::vector_pack_slide_up<1>(v, identity), op, identity);
    }

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::vector_pack_scans_by_shifts_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_broadcast_last(
        Vector v) noexcept
    {
        using value_type = typename Vector::value_type;
        return Vector(
            static_cast<value_type>(get(v, vector_pack_size_v<Vector> - 1)));
    }
}    // namespace hpx::parallel::traits

#endif
