//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/threading_base/thread_pool_base.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads {

    /// \brief The change of a cumulative total since a previous read.
    ///
    /// A total that went down was reset by another reader in between. The
    /// value read is then the best estimate of what is new.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr std::int64_t total_delta(
        std::int64_t current, std::int64_t previous) noexcept
    {
        return current >= previous ? current - previous : current;
    }

    /// \brief The idle rate of a worker or a pool, in units of 0.01 percent.
    ///
    /// The idle rate of an interval is 1 - exec / tfunc, where exec is the
    /// time spent running threads and tfunc the time spent in the scheduling
    /// loop, both summed over all workers concerned. For a pool this is the
    /// ratio of the summed times, not the average of the workers' rates.
    ///
    /// A worker's times only move when a thread phase ends, so an interval
    /// in which no time moved has no data. The workers were then either idle
    /// or in a thread phase that has not ended: if none of them is running a
    /// thread, the rate is 10000 (fully idle), otherwise the last value is
    /// kept.
    HPX_CXX_CORE_EXPORT class idle_rate_tracker
    {
    public:
        /// The value before any interval had time in it: fully idle.
        static constexpr std::int64_t initial_value = 10000;

        constexpr idle_rate_tracker() noexcept = default;

        /// Returns the idle rate of an interval in which \a exec and
        /// \a tfunc time passed (in the same unit). The two times are read
        /// separately while the workers update them, so exec can be a little
        /// larger than tfunc; the ratio is clamped to [0, 1].
        ///
        /// If no tfunc time passed, it returns 10000 if no exec time passed
        /// either and \a running is false, and the last value otherwise.
        /// \a running tells whether any of the workers is running a thread;
        /// it must be read before the times (see thread_pool_base::
        /// is_worker_active).
        constexpr std::int64_t update(
            std::int64_t exec, std::int64_t tfunc, bool running) noexcept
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
                value_ = static_cast<std::int64_t>(10000. * (1. - busy));
            }
            else if (!running && exec <= 0)
            {
                // no thread ran in the interval and none is running now
                value_ = initial_value;
            }
            return value_;
        }

        /// The last value returned by update().
        [[nodiscard]] constexpr std::int64_t value() const noexcept
        {
            return value_;
        }

    private:
        std::int64_t value_ = initial_value;
    };

    /// \brief The statistics of one worker (or of a pool) over an interval.
    ///
    /// The times are in nanoseconds. A value whose configuration option is
    /// off stays at its default: executed threads need
    /// HPX_WITH_THREAD_CUMULATIVE_COUNTS, the stolen threads
    /// HPX_WITH_THREAD_STEALING_COUNTS, and the times and the idle rate
    /// HPX_WITH_THREAD_IDLE_RATES (with HPX_WITH_THREAD_CUMULATIVE_COUNTS).
    HPX_CXX_CORE_EXPORT struct thread_pool_worker_statistics
    {
        /// The length of the queues at the end of the interval.
        std::int64_t queue_length = 0;
        /// Threads that finished in the interval.
        std::int64_t executed_threads = 0;
        /// Threads that other workers took from this worker's queues.
        std::int64_t stolen_from = 0;
        /// Threads this worker took from the queues of other workers.
        std::int64_t stolen_to = 0;
        /// The time spent running threads.
        std::int64_t exec_time = 0;
        /// The time spent in the scheduling loop.
        std::int64_t tfunc_time = 0;
        /// The idle rate, see idle_rate_tracker.
        std::int64_t idle_rate = idle_rate_tracker::initial_value;
    };

    /// \brief Reads the statistics of a thread pool and gives the changes
    ///        since the previous read.
    ///
    /// The pool's getters are read with reset == false, so the reset points
    /// of the performance counters don't move. An object keeps its own
    /// previous totals and is meant for one reader; it is not thread-safe.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT thread_pool_statistics
    {
    public:
        /// Reads the current totals of the first \a num_workers workers of
        /// \a pool. The first update() gives the changes since then.
        thread_pool_statistics(thread_pool_base& pool, std::size_t num_workers);

        /// Reads the totals of all workers and stores the changes since the
        /// previous read.
        void update();

        [[nodiscard]] thread_pool_base& pool() const noexcept
        {
            return *pool_;
        }

        /// The statistics of each worker.
        [[nodiscard]] std::vector<thread_pool_worker_statistics> const&
        workers() const noexcept
        {
            return workers_;
        }

        /// The statistics of the pool: the sums over its workers, with the
        /// idle rate of the summed times.
        [[nodiscard]] thread_pool_worker_statistics const& total()
            const noexcept
        {
            return total_;
        }

        /// The longest queue of a worker at the end of the interval.
        [[nodiscard]] std::int64_t max_queue_length() const noexcept
        {
            return max_queue_length_;
        }

    private:
        struct totals
        {
            bool running = false;
            std::int64_t executed_threads = 0;
            std::int64_t stolen_from = 0;
            std::int64_t stolen_to = 0;
            std::int64_t exec_time = 0;
            std::int64_t tfunc_time = 0;
        };

        totals read(std::size_t num) const;

        thread_pool_base* pool_;
        std::vector<totals> previous_;
        std::vector<idle_rate_tracker> idle_rates_;
        idle_rate_tracker pool_idle_rate_;
        std::vector<thread_pool_worker_statistics> workers_;
        thread_pool_worker_statistics total_;
        std::int64_t max_queue_length_ = 0;
    };
}    // namespace hpx::threads

#include <hpx/config/warnings_suffix.hpp>
