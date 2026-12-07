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
#include <type_traits>
#include <utility>

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_min(
        Vector const& lhs, Vector const& rhs) noexcept
    {
        return (eve::min) (lhs, rhs);
    }

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_max(
        Vector const& lhs, Vector const& rhs) noexcept
    {
        return (eve::max) (lhs, rhs);
    }

    ///////////////////////////////////////////////////////////////////////
    // eve::wide's generator constructor passes the lane index at run time;
    // set the lanes with compile-time indices instead (of a pack of zeros:
    // GCC sees the lanes of an uninitialized pack read when it sets one of
    // them with SVE, -Werror=uninitialized)
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Generator>
        requires(is_vector_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_generate(
        Generator&& gen) noexcept
    {
        using value_type = typename Vector::value_type;
        return []<std::size_t... I>(
                   Generator& g, std::index_sequence<I...>) constexpr {
            Vector result(value_type{});
            (result.set(I,
                 static_cast<value_type>(
                     g(std::integral_constant<std::size_t, I>{}))),
                ...);
            return result;
        }(gen, std::make_index_sequence<vector_pack_size_v<Vector>>{});
    }

    ///////////////////////////////////////////////////////////////////////
    // the lanes of the lower halves of lhs and rhs, alternately: a few
    // shuffles
    HPX_CXX_CORE_EXPORT inline constexpr bool vector_pack_interleave_is_fast =
        true;

    HPX_CXX_CORE_EXPORT template <typename T, eve::width_type Width>
    HPX_HOST_DEVICE HPX_FORCEINLINE eve::wide<T, Width>
    vector_pack_interleave_low(
        eve::wide<T, Width> const& lhs, eve::wide<T, Width> const& rhs) noexcept
    {
        if constexpr (std::is_integral_v<T> &&
            (sizeof(T) == 4 || sizeof(T) == 8))
        {
            // EVE interleaves 32 and 64 bit integers lane by lane with AVX2
            // (vpextrd/vpinsrd), floating point values with shuffles: the
            // lanes are moved as float or double, unchanged
            using F = std::conditional_t<sizeof(T) == 4, float, double>;
            using float_pack = eve::wide<F, Width>;
            auto [low, high] =
                eve::interleave(eve::bit_cast(lhs, eve::as<float_pack>{}),
                    eve::bit_cast(rhs, eve::as<float_pack>{}));
            (void) high;
            return eve::bit_cast(low, eve::as<eve::wide<T, Width>>{});
        }
        else
        {
            auto [low, high] = eve::interleave(lhs, rhs);
            (void) high;
            return low;
        }
    }
}    // namespace hpx::parallel::traits

#endif
