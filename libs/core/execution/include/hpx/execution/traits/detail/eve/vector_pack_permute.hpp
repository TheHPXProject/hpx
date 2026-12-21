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
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_min(
        Vector lhs, Vector rhs) noexcept
    {
        return (eve::min) (lhs, rhs);
    }

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_max(
        Vector lhs, Vector rhs) noexcept
    {
        return (eve::max) (lhs, rhs);
    }

    ///////////////////////////////////////////////////////////////////////
    // eve::wide's generator constructor passes the lane index at run time;
    // set the lanes with compile-time indices instead (of a pack of zeros:
    // GCC sees the lanes of an uninitialized pack read when it sets one of
    // them with SVE, -Werror=uninitialized)
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Generator>
        requires(detail::is_eve_pack_v<Vector>)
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
    // the shuffles with fixed patterns are EVE's named shuffles, which pick
    // the instructions for the pattern (instead of setting the lanes one by
    // one as vector_pack_generate does)
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_reverse(
        Vector v) noexcept
    {
        return eve::reverse(v);
    }

    HPX_CXX_CORE_EXPORT template <std::size_t Group, typename Vector>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_swap_adjacent(
        Vector v) noexcept
    {
        static_assert(Group != 0 && Group < vector_pack_size_v<Vector>,
            "vector_pack_swap_adjacent needs 0 < Group < the pack size");
        return eve::swap_adjacent(
            v, eve::lanes<static_cast<std::ptrdiff_t>(Group)>);
    }

    HPX_CXX_CORE_EXPORT template <std::size_t Group, typename Vector>
        requires(detail::is_eve_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_blend_adjacent(
        Vector lhs, Vector rhs) noexcept
    {
        static_assert(Group != 0 && Group < vector_pack_size_v<Vector>,
            "vector_pack_blend_adjacent needs 0 < Group < the pack size");

        // the groups alternate between lhs and rhs
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return eve::blend(lhs, rhs,
                eve::lanes<static_cast<std::ptrdiff_t>(Group)>,
                eve::pattern<static_cast<std::ptrdiff_t>(I % 2)...>);
        }(std::make_index_sequence<vector_pack_size_v<Vector> / Group>{});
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
