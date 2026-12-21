//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD) ||                         \
    defined(HPX_HAVE_DATAPAR_EMULATION) || defined(HPX_HAVE_DATAPAR_SVE) ||    \
    defined(HPX_HAVE_DATAPAR_RVV)

#include <hpx/execution/traits/detail/simd/vector_pack_get_set.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_min(
        Vector lhs, Vector rhs) noexcept
    {
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        return (std::experimental::min) (lhs, rhs);
#else
        return (hpx::datapar::experimental::min) (lhs, rhs);
#endif
    }

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_max(
        Vector lhs, Vector rhs) noexcept
    {
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        return (std::experimental::max) (lhs, rhs);
#else
        return (hpx::datapar::experimental::max) (lhs, rhs);
#endif
    }

#if !defined(HPX_HAVE_DATAPAR_SVE)
    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Generator>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_generate(
        Generator&& gen) noexcept
    {
        using value_type = typename Vector::value_type;
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        // the generator constructor; gen has to return values, not lane
        // references of another pack (libstdc++ converts those through an
        // integer for fixed_size_simd)
        return Vector([&](auto i) { return static_cast<value_type>(gen(i)); });
#elif defined(HPX_HAVE_DATAPAR_RVV)
        // one load instead of inserting the lanes one by one
        return []<std::size_t... I>(Generator& g, std::index_sequence<I...>) {
            value_type const lanes[] = {static_cast<value_type>(
                g(std::integral_constant<std::size_t, I>{}))...};
            return Vector(lanes, hpx::datapar::experimental::element_aligned);
        }(gen, std::make_index_sequence<vector_pack_size_v<Vector>>{});
#else
        return []<std::size_t... I>(
                   Generator& g, std::index_sequence<I...>) constexpr {
            Vector result;
            (result.set(I,
                 static_cast<value_type>(
                     g(std::integral_constant<std::size_t, I>{}))),
                ...);
            return result;
        }(gen, std::make_index_sequence<vector_pack_size_v<Vector>>{});
#endif
    }
#endif

    ///////////////////////////////////////////////////////////////////////
    // the shuffles with fixed patterns: the emulation, SVE and RVV provide
    // them, std::experimental::simd builds them with vector_pack_generate (its
    // generator constructor, which compiles to shuffles). The packs are taken
    // by value: with lane reads of a const& parameter GCC builds the pack from
    // single-element loads on AArch64
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_reverse(
        Vector v) noexcept
    {
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        constexpr std::size_t size = vector_pack_size_v<Vector>;
        return vector_pack_generate<Vector>([&](auto i) {
            return hpx::parallel::traits::get(v, size - 1 - decltype(i)::value);
        });
#else
        return hpx::datapar::experimental::reverse(v);
#endif
    }

    HPX_CXX_CORE_EXPORT template <std::size_t Group, typename Vector>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_swap_adjacent(
        Vector v) noexcept
    {
        static_assert(Group != 0 && Group < vector_pack_size_v<Vector> &&
                vector_pack_size_v<Vector> % (2 * Group) == 0,
            "vector_pack_swap_adjacent needs 0 < Group < the pack size and "
            "the pack size a multiple of 2 * Group");
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        return vector_pack_generate<Vector>([&](auto i) {
            return hpx::parallel::traits::get(v, decltype(i)::value ^ Group);
        });
#else
        return hpx::datapar::experimental::swap_adjacent<Group>(v);
#endif
    }

    HPX_CXX_CORE_EXPORT template <std::size_t Group, typename Vector>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_blend_adjacent(
        Vector lhs, Vector rhs) noexcept
    {
        static_assert(Group != 0 && Group < vector_pack_size_v<Vector> &&
                vector_pack_size_v<Vector> % (2 * Group) == 0,
            "vector_pack_blend_adjacent needs 0 < Group < the pack size and "
            "the pack size a multiple of 2 * Group");
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        // the groups alternate between lhs and rhs
        return vector_pack_generate<Vector>([&](auto i) {
            if constexpr ((decltype(i)::value & Group) != 0)
                return hpx::parallel::traits::get(rhs, decltype(i)::value);
            else
                return hpx::parallel::traits::get(lhs, decltype(i)::value);
        });
#else
        return hpx::datapar::experimental::blend_adjacent<Group>(lhs, rhs);
#endif
    }

    ///////////////////////////////////////////////////////////////////////
    // the lanes of the lower halves of lhs and rhs, alternately: the
    // emulation, SVE and RVV provide it (lower_half), std::experimental::simd
    // builds it with vector_pack_generate
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
    HPX_CXX_CORE_EXPORT inline constexpr bool vector_pack_interleave_is_fast =
        false;
#else
    HPX_CXX_CORE_EXPORT inline constexpr bool vector_pack_interleave_is_fast =
        true;
#endif

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_ts_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_interleave_low(
        Vector const& lhs, Vector const& rhs) noexcept
    {
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD)
        using value_type = typename Vector::value_type;
        return vector_pack_generate<Vector>([&](auto i) -> value_type {
            if constexpr (i % 2 == 0)
                return lhs[i / 2];
            else
                return rhs[i / 2];
        });
#else
        return hpx::datapar::experimental::lower_half(lhs, rhs);
#endif
    }
}    // namespace hpx::parallel::traits

#endif
