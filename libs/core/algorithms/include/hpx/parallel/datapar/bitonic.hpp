//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Bitonic network building blocks on vector packs (Batcher, AFIPS 1968) for
// the vectorized sort of short ranges (datapar/sort.hpp). The merge kernel
// (datapar/merge.hpp) has the same network in its own form.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>

#include <cstddef>

// The networks need vector_pack_min/max and the shuffles vector_pack_reverse,
// vector_pack_swap_adjacent and vector_pack_blend_adjacent. SVE has them too,
// but the sort's keys of type long long can't be stored there (see
// datapar_merge_value_type_v in datapar/merge.hpp). The algorithms ask
// datapar_backend_traits<Backend>::has_bitonic_network; this macro only
// keeps the networks out of builds whose backend doesn't have them.
#if defined(HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD) ||                         \
    defined(HPX_HAVE_DATAPAR_STD_SIMD) ||                                      \
    defined(HPX_HAVE_DATAPAR_EMULATION) || defined(HPX_HAVE_DATAPAR_EVE) ||    \
    defined(HPX_HAVE_DATAPAR_RVV)
#define HPX_HAVE_DATAPAR_BITONIC_NETWORK 1
#endif

#if defined(HPX_HAVE_DATAPAR_BITONIC_NETWORK)
namespace hpx::parallel::detail::datapar_bitonic {

    // lane-wise first and second of two packs in the sort order (packs by
    // value, as in the merge kernel: GCC keeps them in registers then)
    template <bool Descending, typename V>
    [[nodiscard]] HPX_FORCEINLINE V first_of(V lhs, V rhs) noexcept
    {
        if constexpr (Descending)
            return traits::vector_pack_max(lhs, rhs);
        else
            return traits::vector_pack_min(lhs, rhs);
    }

    template <bool Descending, typename V>
    [[nodiscard]] HPX_FORCEINLINE V second_of(V lhs, V rhs) noexcept
    {
        if constexpr (Descending)
            return traits::vector_pack_min(lhs, rhs);
        else
            return traits::vector_pack_max(lhs, rhs);
    }

    // the pack with its lanes in reverse order (the shuffles with fixed
    // patterns compile to a few instructions; a pack built lane by lane goes
    // through memory with some compilers)
    template <typename V>
    [[nodiscard]] HPX_FORCEINLINE V reverse(V v) noexcept
    {
        return traits::vector_pack_reverse(v);
    }

    // lane i is lane i ^ (Block - 1) of v: each block of Block lanes in
    // reverse order, the swaps of the groups of Block / 2, ..., 1 lanes
    template <std::size_t Block, typename V>
    [[nodiscard]] HPX_FORCEINLINE V mirror(V v) noexcept
    {
        if constexpr (Block <= 1)
        {
            return v;
        }
        else
        {
            return mirror<Block / 2>(
                traits::vector_pack_swap_adjacent<Block / 2>(v));
        }
    }

    // one compare-exchange stage: lane i is compared with lane i ^ Distance,
    // the lane with the bit Distance clear takes the first of the two
    template <std::size_t Distance, bool Descending, typename V>
    [[nodiscard]] HPX_FORCEINLINE V exchange(V v) noexcept
    {
        V const partner = traits::vector_pack_swap_adjacent<Distance>(v);
        return traits::vector_pack_blend_adjacent<Distance>(
            first_of<Descending>(v, partner),
            second_of<Descending>(v, partner));
    }

    // sort a bitonic pack: the stages of distance Distance, Distance / 2,
    // ..., 1
    template <std::size_t Distance, bool Descending, typename V>
    [[nodiscard]] V sort_bitonic(V v) noexcept
    {
        if constexpr (Distance == 0)
        {
            return v;
        }
        else
        {
            return sort_bitonic<Distance / 2, Descending>(
                exchange<Distance, Descending>(v));
        }
    }

    // merge two sorted packs into the sorted packs lo and hi (a and b are
    // taken by value, so lo or hi may be one of the arguments)
    template <bool Descending, typename V>
    HPX_FORCEINLINE void merge(V a, V b, V& lo, V& hi) noexcept
    {
        constexpr std::size_t size = traits::vector_pack_size_v<V>;
        V const rev_b = reverse(b);
        lo = sort_bitonic<size / 2, Descending>(first_of<Descending>(a, rev_b));
        hi =
            sort_bitonic<size / 2, Descending>(second_of<Descending>(a, rev_b));
    }
}    // namespace hpx::parallel::detail::datapar_bitonic
#endif
#endif
