//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto get(
        Vector& vec, std::size_t index) noexcept
    {
        HPX_ASSERT(index < vector_pack_size_v<Vector>);
        return vec[static_cast<int>(index)];
    }

    ///////////////////////////////////////////////////////////////////////
    // std::simd has no element assignment: the pack is generated anew, with
    // val in lane index and the old values elsewhere
    HPX_CXX_CORE_EXPORT template <typename Vector, typename T>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto set(
        Vector& vec, std::size_t index, T val) noexcept
    {
        HPX_ASSERT(index < vector_pack_size_v<Vector>);

        using value_type = Vector::value_type;
        Vector const old = vec;
        int const lane = static_cast<int>(index);
        vec = Vector([&](auto i) {
            return i == lane ? static_cast<value_type>(val) : old[i];
        });
    }

    ///////////////////////////////////////////////////////////////////////
    namespace detail {

        // the lane indices 0, 1, ..., N - 1 as a constant pack (std::simd
        // is constexpr, unlike std::experimental::simd)
        template <typename Vector>
        inline constexpr Vector std_simd_lane_indices = Vector(
            [](auto i) { return static_cast<typename Vector::value_type>(i); });
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_iota() noexcept
    {
        return detail::std_simd_lane_indices<Vector>;
    }
}    // namespace hpx::parallel::traits

#endif
