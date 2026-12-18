//  Copyright (c) 2022 Srinivas Yadav
//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)

#include <hpx/assert.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <numeric>
#endif

namespace hpx::parallel::traits {

#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
    namespace detail {

        // the lane indices 0, 1, ..., N - 1, for loading them into a pack
        // (std::experimental::simd can't be constexpr)
        template <typename T, std::size_t N>
        inline constexpr std::array<T, N> lane_indices = [] {
            std::array<T, N> result{};
            std::iota(result.begin(), result.end(), T(0));
            return result;
        }();
    }    // namespace detail
#endif

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto get(
        Vector& vec, std::size_t index) noexcept
    {
        return vec[index];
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
    HPX_CXX_CORE_EXPORT template <typename Vector, typename T>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE auto set(
        Vector& vec, std::size_t index, T val) noexcept
    {
        hpx::datapar::experimental::set(vec, index, val);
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
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_iota() noexcept
    {
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        // one load of the constant lane indices
        using value_type = typename Vector::value_type;
        return Vector(
            detail::lane_indices<value_type, vector_pack_size_v<Vector>>.data(),
            hpx::datapar::experimental::element_aligned);
#elif defined(HPX_HAVE_DATAPAR_RVV)
        // RVV has an instruction for this
        return Vector::iota();
#else
        // the emulation and SVE keep the lane indices
        return Vector(Vector::index0123);
#endif
    }
}    // namespace hpx::parallel::traits

#endif
