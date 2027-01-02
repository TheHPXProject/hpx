//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// nvcc can't parse EVE or libstdc++'s <experimental/simd>, but it has to
// compile the datapar algorithms: they come with the headers of the algorithms.
// CUDA sources use the emulated packs instead, whatever backends are configured.
// All headers that look at the backend's macros have to include this one first.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR) && defined(__CUDACC__)

#undef HPX_HAVE_DATAPAR_EVE
#undef HPX_HAVE_DATAPAR_STD_EXPERIMENTAL_SIMD
#undef HPX_HAVE_DATAPAR_STD_SIMD
#undef HPX_HAVE_DATAPAR_SVE
#undef HPX_HAVE_DATAPAR_RVV

#undef HPX_HAVE_DATAPAR_DEFAULT_EVE
#undef HPX_HAVE_DATAPAR_DEFAULT_STD_EXPERIMENTAL_SIMD
#undef HPX_HAVE_DATAPAR_DEFAULT_STD_SIMD
#undef HPX_HAVE_DATAPAR_DEFAULT_SVE
#undef HPX_HAVE_DATAPAR_DEFAULT_RVV

#if !defined(HPX_HAVE_DATAPAR_EMULATION)
#define HPX_HAVE_DATAPAR_EMULATION
#endif
#if !defined(HPX_HAVE_DATAPAR_DEFAULT_EMULATION)
#define HPX_HAVE_DATAPAR_DEFAULT_EMULATION
#endif
#if !defined(HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD)
#define HPX_HAVE_DATAPAR_EXPERIMENTAL_SIMD
#endif

#endif
