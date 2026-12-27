//  Copyright (c) 2007-2018 Hartmut Kaiser
//  Copyright (c) 2018 Thomas Heller
//  Copyright (c) 2011 Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config/compiler_specific.hpp>
#include <hpx/config/debug.hpp>
#include <hpx/config/defines.hpp>

///////////////////////////////////////////////////////////////////////////////

// clang-format off
#if !defined(HPX_THREADS_STACK_OVERHEAD)
#  if defined(HPX_DEBUG)
#    if defined(HPX_GCC_VERSION)
#      define HPX_THREADS_STACK_OVERHEAD 0x3000
#    else
#      define HPX_THREADS_STACK_OVERHEAD 0x2800
#    endif
#  else
#    if defined(HPX_INTEL_VERSION)
#      define HPX_THREADS_STACK_OVERHEAD 0x2800
#    elif defined(HPX_MSVC)
// MSVC uses up to about 3 KB of stack before an HPX thread function runs
#      define HPX_THREADS_STACK_OVERHEAD 0x1000
#    else
#      define HPX_THREADS_STACK_OVERHEAD 0x800
#    endif
#  endif
#endif

// The sanitizers keep bookkeeping for every frame of a thread's stack: the
// address sanitizer its fake stacks, the thread sanitizer its shadow stack plus
// the state of the fiber the thread runs on. The sizes below leave no room for
// that, so sanitizer builds (clang and GCC alike) get considerably larger
// default stack sizes.
//
// HPX can enable the sanitizers through its own CMake options, which set the
// HPX_HAVE_*_SANITIZER macros, but they can also be enabled on the compiler
// command line alone, so clang is asked as well.
#if defined(HPX_HAVE_ADDRESS_SANITIZER) || defined(HPX_HAVE_THREAD_SANITIZER)
#  define HPX_DETAIL_LARGER_STACK_SIZES
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#    define HPX_DETAIL_LARGER_STACK_SIZES
#  endif
#endif

#if !defined(HPX_SMALL_STACK_SIZE)
#  if defined(HPX_DETAIL_LARGER_STACK_SIZES)
#    define HPX_SMALL_STACK_SIZE_TARGET  0x40000       // 256kByte
#  endif
#endif

#if !defined(HPX_SMALL_STACK_SIZE)
#  if !defined(HPX_SMALL_STACK_SIZE_TARGET)
#    if defined(HPX_WINDOWS) && !defined(HPX_HAVE_GENERIC_CONTEXT_COROUTINES)
#      define HPX_SMALL_STACK_SIZE_TARGET    0x4000        // 16kByte
#    else
#      if defined(HPX_DEBUG)
#        define HPX_SMALL_STACK_SIZE_TARGET  0x20000       // 128kByte
#      else
#        if defined(__powerpc__) || defined(__INTEL_COMPILER)
#           define HPX_SMALL_STACK_SIZE_TARGET  0x20000       // 128kByte
#        else
#           define HPX_SMALL_STACK_SIZE_TARGET  0x10000        // 64kByte
#        endif
#      endif
#    endif
#  endif
#
#  if HPX_SMALL_STACK_SIZE_TARGET < (2 * HPX_THREADS_STACK_OVERHEAD)
#    define HPX_SMALL_STACK_SIZE (2 * HPX_THREADS_STACK_OVERHEAD)
#  else
#    define HPX_SMALL_STACK_SIZE HPX_SMALL_STACK_SIZE_TARGET
#  endif
#endif

#if !defined(HPX_MEDIUM_STACK_SIZE)
#  if defined(HPX_DETAIL_LARGER_STACK_SIZES)
// 128kByte are not enough for the shadow state of the thread sanitizer
#    define HPX_MEDIUM_STACK_SIZE 0x0100000       // 1MByte
#  else
#    define HPX_MEDIUM_STACK_SIZE 0x0020000       // 128kByte
#  endif
#endif
#if !defined(HPX_LARGE_STACK_SIZE)
#  define HPX_LARGE_STACK_SIZE    0x0200000       // 2MByte
#endif
#if !defined(HPX_HUGE_STACK_SIZE)
#  define HPX_HUGE_STACK_SIZE     0x2000000       // 32MByte
#endif
#if defined(HPX_DETAIL_LARGER_STACK_SIZES)
#  undef HPX_DETAIL_LARGER_STACK_SIZES
#endif
// clang-format on
