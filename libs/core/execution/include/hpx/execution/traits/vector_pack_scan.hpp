//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Prefixes of the lanes of a pack, for the scan algorithms:
//
//  - vector_pack_inclusive_scan(v, op, identity): lane i holds
//    v[0] op v[1] op ... op v[i]
//  - vector_pack_exclusive_scan(v, op, identity): lane 0 holds identity,
//    lane i > 0 holds v[0] op ... op v[i - 1]
//  - vector_pack_broadcast_last(v): every lane holds the last lane of v
//
// op is called with packs and must be associative and commutative (the
// backends combine the lanes in any order); identity is op's neutral value
// (op(identity, x) == x for every x), which the shifted-in lanes hold.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

// (CUDA: the emulation, see datapar_backend_cuda.hpp)
#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_scan.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_scan.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_scan.hpp>

#endif
