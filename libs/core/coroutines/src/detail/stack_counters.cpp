//  Copyright (c) 2026 Hammad Hashmi
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0.
//  (See accompanying file LICENSE_1_0.txt or copy at
//  http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_COROUTINE_COUNTERS)

#include <hpx/coroutines/detail/stack_counters.hpp>
#include <hpx/modules/util.hpp>

#include <atomic>
#include <cstdint>

namespace hpx::threads::coroutines::detail {

    namespace {

        std::atomic<std::int64_t> stack_unbind_counter(0);
        std::atomic<std::int64_t> stack_recycle_counter(0);
    }    // namespace

    std::uint64_t increment_stack_unbind_counter() noexcept
    {
        return ++stack_unbind_counter;
    }

    std::uint64_t increment_stack_recycle_counter() noexcept
    {
        return ++stack_recycle_counter;
    }

    std::uint64_t read_stack_unbind_counter(bool reset) noexcept
    {
        return util::get_and_reset_value(stack_unbind_counter, reset);
    }

    std::uint64_t read_stack_recycle_counter(bool reset) noexcept
    {
        return util::get_and_reset_value(stack_recycle_counter, reset);
    }
}    // namespace hpx::threads::coroutines::detail

#endif
