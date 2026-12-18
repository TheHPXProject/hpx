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
        std::atomic_thread_fence(order);
    }
}    // namespace hpx
