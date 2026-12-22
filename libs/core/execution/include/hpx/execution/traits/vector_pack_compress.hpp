//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Storing the lanes of a pack selected by a mask one after the other
// (compressing them to the beginning):
//
//   hpx::parallel::traits::vector_pack_compress_store(value, mask, dest)
//   hpx::parallel::traits::vector_pack_compress_store_unsafe(
//       value, mask, dest)
//
// Both store the lanes of value whose lane of mask is true to dest, dest + 1,
// ... in the order of the lanes and return the pointer after the last one
// stored. vector_pack_compress_store writes only these elements;
// vector_pack_compress_store_unsafe may write up to as many elements as the
// pack has lanes, the ones after the returned pointer with unspecified
// values (dest has to point to room for all lanes), which can be faster.
// EVE (HPX_HAVE_DATAPAR_EVE), RVV (HPX_HAVE_DATAPAR_RVV) and SVE
// (HPX_HAVE_DATAPAR_SVE, with compress() of the SVE library, or compact() of
// older versions for elements of 4 and 8 bytes) compress with their pack
// operations; the other backends store the lanes one at a time.
//
//   hpx::parallel::traits::vector_pack_compresses_v<Vector>
//
// is true for the packs that are compressed with pack operations.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

namespace hpx::parallel::traits {

    // (the backends specialize this for their packs; more than one backend
    // may be configured)
    HPX_CXX_CORE_EXPORT template <typename Vector>
    inline constexpr bool vector_pack_compresses_v = false;
}    // namespace hpx::parallel::traits

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_compress.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_compress.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_compress.hpp>

#endif
