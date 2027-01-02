//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file atomic_thread_fence.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

namespace hpx {

    /// Same as std::atomic_thread_fence. On RISC-V, a fence with
    /// std::memory_order_seq_cst additionally orders accesses to device memory
    /// (for instance, the memory of another device that is mapped into this
    /// process), which std::atomic_thread_fence doesn't do there.
    ///
    /// \note ThreadSanitizer does not model standalone fences. A fence that
    ///       orders non-atomic data therefore does not create the
    ///       happens-before edge the code relies on, and ThreadSanitizer
    ///       reports a race (see #8499). GCC additionally warns with -Wtsan on
    ///       every fence in a -fsanitize=thread build, which breaks -Werror
    ///       builds. The fence itself is kept, since it is part of the memory
    ///       ordering of the callers, but this wrapper is the one place where
    ///       that warning is suppressed, so that the library compiles with
    ///       -Werror under ThreadSanitizer.
    ///
    /// \param order [in] The memory ordering of the fence.
    HPX_CXX_CORE_EXPORT inline void atomic_thread_fence(
        std::memory_order const order) noexcept
    {
#if defined(__riscv)
        // std::atomic_thread_fence orders accesses to normal memory only
        if (order == std::memory_order_seq_cst)
        {
            __asm__ __volatile__("fence iorw, iorw" ::: "memory");
            return;
        }
#endif
#if defined(__GNUC__) && !defined(__clang__) && (__GNUC__ >= 11)
        // ThreadSanitizer ignores fences, see the note above
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtsan"
#endif
        std::atomic_thread_fence(order);
#if defined(__GNUC__) && !defined(__clang__) && (__GNUC__ >= 11)
#pragma GCC diagnostic pop
#endif
    }
}    // namespace hpx
