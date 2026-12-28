//  Copyright (c) 2012-2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config/compiler_specific.hpp>

#if defined(DOXYGEN)
/// Marks a function to be forced inline.
#define HPX_FORCEINLINE
/// Marks a function to be forced inline, in Debug builds as well (where
/// HPX_FORCEINLINE only marks it inline): for functions whose inlining a
/// build needs, not only performance.
#define HPX_ALWAYS_INLINE
/// Marks the call operator of a lambda to be forced inline: for the lambdas the
/// algorithms give to their own loops, which GCC calls once per element if the
/// translation unit has grown too much. Goes behind the parameters, \a mutable
/// and \a noexcept, and before the return type: only GCC accepts an attribute
/// there, the macro is empty for all other compilers.
#define HPX_LAMBDA_FORCEINLINE
/// Marks a function whose calls are all inlined into it (where the compiler
/// can), the ones the functions it inlines make as well: for the functions
/// that hold a hot loop. Forced inlining of the functions called in the loop
/// isn't enough, a library may leave its own inner functions to the
/// compiler's limits, which a large translation unit exhausts.
#define HPX_FLATTEN
#else

// clang-format off
#if !defined(HPX_FORCEINLINE)
#   if defined(HPX_DEBUG)
#       define HPX_FORCEINLINE inline
#   elif defined(__NVCC__) || defined(__CUDACC__)
#       define HPX_FORCEINLINE inline
#   elif defined(HPX_MSVC)
#       define HPX_FORCEINLINE __forceinline
#   elif defined(__GNUC__)
#       define HPX_FORCEINLINE inline __attribute__ ((__always_inline__))
#   else
#       define HPX_FORCEINLINE inline
#   endif
#endif

#if !defined(HPX_ALWAYS_INLINE)
#   if defined(__forceinline__)
        // CUDA and HIP
#       define HPX_ALWAYS_INLINE __forceinline__
#   elif defined(HPX_MSVC)
#       define HPX_ALWAYS_INLINE __forceinline
#   elif defined(__GNUC__)
        // gcc, clang and the compilers based on them
#       define HPX_ALWAYS_INLINE inline __attribute__ ((__always_inline__))
#   else
#       define HPX_ALWAYS_INLINE inline
#   endif
#endif

#if !defined(HPX_LAMBDA_FORCEINLINE)
#   if defined(HPX_DEBUG) || defined(__NVCC__) || defined(__CUDACC__)
#       define HPX_LAMBDA_FORCEINLINE
#   elif defined(HPX_GCC_VERSION) && !defined(HPX_CLANG_VERSION)
#       define HPX_LAMBDA_FORCEINLINE __attribute__ ((__always_inline__))
#   else
#       define HPX_LAMBDA_FORCEINLINE
#   endif
#endif

#if !defined(HPX_FLATTEN)
#   if defined(HPX_DEBUG) || defined(__NVCC__) || defined(__CUDACC__)
#       define HPX_FLATTEN
#   elif defined(__GNUC__)
#       define HPX_FLATTEN __attribute__ ((__flatten__))
#   else
#       define HPX_FLATTEN
#   endif
#endif
// clang-format on
#endif
