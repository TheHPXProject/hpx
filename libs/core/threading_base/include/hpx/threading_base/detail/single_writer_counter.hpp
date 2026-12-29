//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstdint>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

namespace hpx::threads::detail {

    ///////////////////////////////////////////////////////////////////////////
    // A counter only the worker's own OS thread writes, while other threads
    // may read it. A relaxed load and store is enough for a single writer and
    // costs the same as the plain increment it replaces.
    HPX_CXX_CORE_EXPORT class single_writer_counter
    {
    public:
        [[nodiscard]] std::int64_t load() const noexcept
        {
            return value_.load(std::memory_order_relaxed);
        }

        void store(std::int64_t const value) noexcept
        {
            value_.store(value, std::memory_order_relaxed);
        }

        void add(std::int64_t const n) noexcept
        {
            store(load() + n);
        }

    private:
        std::atomic<std::int64_t> value_{0};
    };
}    // namespace hpx::threads::detail
