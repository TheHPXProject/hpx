//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/assert.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto get(
        Vector& vec, std::size_t index) noexcept
    {
        HPX_ASSERT(index < vector_pack_size_v<Vector>);
        return vec[static_cast<int>(index)];
    }

    HPX_CXX_CORE_EXPORT template <typename Scalar>
        requires(is_scalar_vector_pack_v<Scalar>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto get(
        Scalar& sc, [[maybe_unused]] std::size_t const index) noexcept
    {
        HPX_ASSERT(index == 0);
        return sc;
    }

    ///////////////////////////////////////////////////////////////////////
    // std::simd has no element assignment: the pack is generated anew, with
    // val in lane index and the old values elsewhere
    HPX_CXX_CORE_EXPORT template <typename Vector, typename T>
        requires(is_vector_pack_v<Vector>)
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

    HPX_CXX_CORE_EXPORT template <typename Scalar, typename T>
        requires(is_scalar_vector_pack_v<Scalar>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto set(
        Scalar& sc, [[maybe_unused]] std::size_t const index, T val) noexcept
    {
        HPX_ASSERT(index == 0);
        sc = val;
    }

    ///////////////////////////////////////////////////////////////////////
    namespace detail {

        // the lane indices 0, 1, ..., N - 1 as a constant pack (std::simd
        // is constexpr, unlike std::experimental::simd)
        template <typename Vector>
        inline constexpr Vector lane_indices = Vector(
            [](auto i) { return static_cast<typename Vector::value_type>(i); });
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_iota() noexcept
    {
        return detail::lane_indices<Vector>;
    }
}    // namespace hpx::parallel::traits

#endif
