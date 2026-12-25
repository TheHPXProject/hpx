//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR_STD_SIMD)

#include <hpx/execution/traits/detail/std_simd/vector_pack_get_set.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_simd.hpp>
#include <hpx/execution/traits/vector_pack_alignment_size.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::parallel::traits {

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_min(
        Vector const& lhs, Vector const& rhs) noexcept
    {
        return (std::simd::min) (lhs, rhs);
    }

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_max(
        Vector const& lhs, Vector const& rhs) noexcept
    {
        return (std::simd::max) (lhs, rhs);
    }

    ///////////////////////////////////////////////////////////////////////
    // the generator constructor; it passes the lane as an integral_constant
    // of std::simd's signed size type, gen takes one of std::size_t
    HPX_CXX_CORE_EXPORT template <typename Vector, typename Generator>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_generate(
        Generator&& gen) noexcept
    {
        using value_type = Vector::value_type;
        return Vector([&](auto i) {
            return static_cast<value_type>(
                gen(std::integral_constant<std::size_t, decltype(i)::value>{}));
        });
    }

    ///////////////////////////////////////////////////////////////////////
    // the shuffles with fixed patterns. The permutations of one pack use
    // std::simd's permute: built with vector_pack_generate the sort networks
    // take about twice as long with AVX-512 (GCC 16), and GCC warns about
    // uninitialized packs there. The blend uses vector_pack_generate, which
    // is faster in the networks than std::simd's select. The packs are taken
    // by value, as for std::experimental::simd
    // (packs of a number of lanes that isn't a power of two are reversed
    // lane by lane: libstdc++'s permute (GCC 16) gives __builtin_shufflevector
    // the second register of a pack that spans two, which for three lanes of
    // 8 bytes holds a single lane and isn't a vector)
    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_reverse(
        Vector v) noexcept
    {
        constexpr std::size_t size = vector_pack_size_v<Vector>;
        if constexpr ((size & (size - 1)) == 0)
        {
            return std::simd::permute(
                v, [](int i, int n) { return n - 1 - i; });
        }
        else
        {
            return vector_pack_generate<Vector>(
                [&v](auto i) { return v[size - 1 - decltype(i)::value]; });
        }
    }

    HPX_CXX_CORE_EXPORT template <std::size_t Group, typename Vector>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_swap_adjacent(
        Vector v) noexcept
    {
        static_assert(Group != 0 && Group < vector_pack_size_v<Vector> &&
                vector_pack_size_v<Vector> % (2 * Group) == 0,
            "vector_pack_swap_adjacent needs 0 < Group < the pack size and "
            "the pack size a multiple of 2 * Group");
        return std::simd::permute(
            v, [](int i) { return i ^ static_cast<int>(Group); });
    }

    HPX_CXX_CORE_EXPORT template <std::size_t Group, typename Vector>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_blend_adjacent(
        Vector lhs, Vector rhs) noexcept
    {
        static_assert(Group != 0 && Group < vector_pack_size_v<Vector> &&
                vector_pack_size_v<Vector> % (2 * Group) == 0,
            "vector_pack_blend_adjacent needs 0 < Group < the pack size and "
            "the pack size a multiple of 2 * Group");

        // the groups alternate between lhs and rhs
        return vector_pack_generate<Vector>([&](auto i) {
            if constexpr ((decltype(i)::value & Group) != 0)
                return hpx::parallel::traits::get(rhs, decltype(i)::value);
            else
                return hpx::parallel::traits::get(lhs, decltype(i)::value);
        });
    }

    ///////////////////////////////////////////////////////////////////////
    // a[0], b[0], a[1], b[1], ...: built with the generator constructor, as
    // for std::experimental::simd, which is no faster than the scalar loops
    // using it (datapar_backend_traits' has_fast_interleave is false)

    HPX_CXX_CORE_EXPORT template <typename Vector>
        requires(detail::is_std_simd_pack_v<Vector>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Vector vector_pack_interleave_low(
        Vector const& lhs, Vector const& rhs) noexcept
    {
        using value_type = Vector::value_type;
        return vector_pack_generate<Vector>([&](auto i) -> value_type {
            if constexpr (i % 2 == 0)
                return lhs[static_cast<int>(i / 2)];
            else
                return rhs[static_cast<int>(i / 2)];
        });
    }
}    // namespace hpx::parallel::traits

#endif
