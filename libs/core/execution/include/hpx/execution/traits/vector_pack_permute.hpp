//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Lane-wise minimum and maximum of two packs, shuffles with fixed patterns,
// and a pack built lane by lane from a generator called with each lane's
// index as a compile-time constant:
//
//   hpx::parallel::traits::vector_pack_min(a, b)
//   hpx::parallel::traits::vector_pack_max(a, b)
//   hpx::parallel::traits::vector_pack_reverse(a)
//   hpx::parallel::traits::vector_pack_swap_adjacent<G>(a)
//   hpx::parallel::traits::vector_pack_blend_adjacent<G>(a, b)
//   hpx::parallel::traits::vector_pack_generate<Vector>(gen)
//   hpx::parallel::traits::vector_pack_interleave_low(a, b)
//
// vector_pack_reverse gives the lanes in reverse order. G is a power of two
// less than the pack size: vector_pack_swap_adjacent swaps the adjacent groups
// of G lanes (lane i is lane i ^ G of a), vector_pack_blend_adjacent takes the
// groups of G lanes alternately from a and b (lane i of b if i & G, of a
// otherwise). gen(std::integral_constant<std::size_t, I>{}) returns the value
// of lane I; the shuffles compile to fewer instructions than the same
// permutations through vector_pack_generate. vector_pack_interleave_low
// returns a[0], b[0], a[1], b[1], ... (the lanes of the lower halves of a and
// b, alternately); datapar_backend_traits<Backend>::has_fast_interleave is
// true where the backend provides it (EVE, SVE, RVV, the emulation), false
// where it is built with vector_pack_generate (std::experimental::simd,
// std::simd; see vector_pack_backend.hpp).
//
// The backends std::experimental::simd (HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD),
// std::simd (HPX_HAVE_DATAPAR_STD_SIMD), the emulation
// (HPX_HAVE_DATAPAR_EMULATION), RVV (HPX_HAVE_DATAPAR_RVV) and EVE
// (HPX_HAVE_DATAPAR_EVE) provide all of these; SVE (HPX_HAVE_DATAPAR_SVE)
// provides all but vector_pack_generate.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_permute.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_permute.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_permute.hpp>

#endif
