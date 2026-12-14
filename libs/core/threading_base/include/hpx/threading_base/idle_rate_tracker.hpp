//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_THREAD_IDLE_RATES)

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads {

    /// \brief The idle rate of a worker or a pool, in units of 0.01 percent.
    ///
    /// The idle rate of an interval is 1 - exec / tfunc, where exec is the
    /// time spent running threads and tfunc the time spent in the scheduling
    /// loop, both summed over all workers concerned. For a pool this is the
    /// ratio of the summed times, not the average of the workers' rates.
    ///
    /// A worker's times move when one of its thread phases ends and, while
    /// it is idle, after each backoff step of its scheduling loop (a sleep
    /// or a spin), so that an idle worker's rate goes to 10000. An interval
    /// in which no time moved has no data (a thread phase that has not
    /// ended, or an idle worker between two steps): the last value is kept.
    HPX_CXX_CORE_EXPORT class idle_rate_tracker
    {
    public:
        /// The value before any interval had time in it: fully idle.
        static constexpr std::int64_t initial_value = 10000;

        constexpr idle_rate_tracker() noexcept = default;

        idle_rate_tracker(idle_rate_tracker const& rhs) noexcept
          : value_(rhs.value())
        {
        }

        idle_rate_tracker& operator=(idle_rate_tracker const& rhs) noexcept
        {
            value_.store(rhs.value(), std::memory_order_relaxed);
            return *this;
        }

        /// Returns the idle rate of an interval in which \a exec and
        /// \a tfunc time passed (in the same unit). The two times are read
        /// separately while the workers update them, so exec can be a little
        /// larger than tfunc; the ratio is clamped to [0, 1].
        ///
        /// If no tfunc time passed, it returns the last value.
        std::int64_t update(std::int64_t exec, std::int64_t tfunc) noexcept
        {
            if (tfunc > 0)
            {
                double busy = 0.0;
                if (exec > 0)
                {
                    busy =
                        static_cast<double>(exec) / static_cast<double>(tfunc);
                    if (busy > 1.0)
                        busy = 1.0;
                }
                auto const rate =
                    static_cast<std::int64_t>(10000. * (1. - busy));
                value_.store(rate, std::memory_order_relaxed);
                return rate;
            }
            return value_.load(std::memory_order_relaxed);
        }

        /// The last value returned by update().
        [[nodiscard]] std::int64_t value() const noexcept
        {
            return value_.load(std::memory_order_relaxed);
        }

    private:
        // Two reads of an idle-rate counter can update it at the same time.
        // Relaxed is enough: each read returns its own value, and the last
        // value is that of one of them; nothing else is ordered by it.
        std::atomic<std::int64_t> value_{initial_value};
    };
}    // namespace hpx::threads

#include <hpx/config/warnings_suffix.hpp>

#endif
