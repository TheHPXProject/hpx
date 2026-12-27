//  Copyright (c) 2026 Hammad Hashmi
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_COROUTINE_COUNTERS)

#include <cstdint>

namespace hpx::threads::coroutines::detail {

    // The numbers of thread stacks that were unbound (their memory handed
    // back to the operating system) and recycled (reset for another thread),
    // counted for all context implementations together. The counters are
    // defined in hpx_core: function-local statics in the inline functions of
    // the context classes would exist once per shared library built with
    // hidden visibility, and a module other than hpx_core (the performance
    // counters in hpx_full, for instance) would read its own copy, which
    // stays at zero.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::uint64_t
    increment_stack_unbind_counter() noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::uint64_t
    increment_stack_recycle_counter() noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::uint64_t read_stack_unbind_counter(
        bool reset) noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::uint64_t
    read_stack_recycle_counter(bool reset) noexcept;
}    // namespace hpx::threads::coroutines::detail

#endif
