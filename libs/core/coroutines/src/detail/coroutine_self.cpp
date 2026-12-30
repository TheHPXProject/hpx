//  Copyright (c) 2008-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/coroutines/detail/coroutine_self.hpp>

namespace hpx::threads::coroutines::detail {

    // Not inlined, and with a fence: a task that was suspended can
    // continue on another worker, and has to use that one's (see #6540)
    HPX_NOINLINE coroutine_self*& coroutine_self::local_self() noexcept
    {
        HPX_COMPILER_FENCE;
        static thread_local coroutine_self* local_self_ = nullptr;
        return local_self_;
    }
}    // namespace hpx::threads::coroutines::detail
