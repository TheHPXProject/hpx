//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Access to single lanes of a pack, and a pack of the lane indices:
//
//   hpx::parallel::traits::get(v, i)
//   hpx::parallel::traits::set(v, i, value)
//   hpx::parallel::traits::vector_pack_iota<Vector>()
//
// vector_pack_iota returns the pack 0, 1, ..., size - 1 (like std::simd::iota
// of P3319); a pack of consecutive indices starting at i is
// vector_pack_iota<Vector>() + Vector(i).

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)

#include <hpx/execution/traits/detail/datapar_backend_cuda.hpp>
#include <hpx/execution/traits/detail/eve/vector_pack_get_set.hpp>
#include <hpx/execution/traits/detail/simd/vector_pack_get_set.hpp>
#include <hpx/execution/traits/detail/std_simd/vector_pack_get_set.hpp>

#endif
