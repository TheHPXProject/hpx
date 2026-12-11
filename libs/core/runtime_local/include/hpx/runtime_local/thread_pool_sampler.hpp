//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file thread_pool_sampler.hpp
/// \brief Samples the statistics of the local thread pools at a fixed
///        interval from a separate operating system thread.
///
/// The sampler is for observing a program (plots in a tracing tool, or the
/// latest values in builds without performance counters). It changes
/// nothing in the scheduling; a scheduler_tuner gets its input from the
/// scheduler's tuning counters instead.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace hpx::threads {

    /// What the sampler read for one worker thread of a pool in one sample.
    /// The counts are the changes since the previous sample, or -1 if the
    /// build doesn't keep them. The sampler doesn't reset the counters it
    /// reads; if another reader resets them (a performance counter read with
    /// reset), the counts of that sample are too low.
    HPX_CXX_CORE_EXPORT struct thread_pool_sampler_worker_sample
    {
        /// The threads waiting in the worker's queues when it was sampled
        /// (pending and staged, as thread_pool_base::get_queue_length counts
        /// them). Which queues that covers depends on the scheduler: with the
        /// local priority and work-requesting schedulers the last worker's
        /// value includes the pool's low priority queue.
        std::int64_t queue_length = 0;

        /// The threads the worker ran to completion
        /// (HPX_WITH_THREAD_CUMULATIVE_COUNTS, ON by default).
        std::int64_t executed_threads = -1;

        /// The threads other workers took from this worker's queues, and the
        /// threads this worker took from other workers' queues
        /// (HPX_WITH_THREAD_STEALING_COUNTS, OFF by default).
        std::int64_t stolen_from = -1;
        std::int64_t stolen_to = -1;

        /// The share of the scheduling loop's time not spent in thread
        /// functions, from 0 to 1 (HPX_WITH_THREAD_IDLE_RATES, OFF by
        /// default, and HPX_WITH_THREAD_CUMULATIVE_COUNTS), so scheduling
        /// overhead and background work count as idle. The loop updates its
        /// times only when a thread returns, so the value covers the time
        /// between the last returns before the previous and this sample, and
        /// is -1 if no thread returned in between: a worker that stays idle,
        /// or runs one long thread, has no value.
        double idle_rate = -1.0;
    };

    /// What the sampler read for one thread pool in one sample.
    HPX_CXX_CORE_EXPORT struct thread_pool_sampler_sample
    {
        std::string pool_name;

        /// The number of the sample, counting from 1, when it was taken, and
        /// the time since the previous one.
        std::uint64_t sequence = 0;
        std::chrono::steady_clock::time_point timestamp;
        std::chrono::nanoseconds interval{0};

        /// One entry for each worker thread of the pool.
        std::vector<thread_pool_sampler_worker_sample> workers;

        /// The sums over the workers (-1 if the build doesn't keep them) and
        /// the longest queue.
        std::int64_t queue_length = 0;
        std::int64_t max_queue_length = 0;
        std::int64_t executed_threads = -1;
        std::int64_t stolen = -1;

        /// The mean idle rate of the workers that have one in this sample,
        /// and how many have one (-1 and 0 if none has). Workers without a
        /// value, such as idle ones, are left out of the mean.
        double idle_rate = -1.0;
        std::size_t idle_rate_workers = 0;
    };

    /// How long the samples took, to measure the sampler's own cost. The
    /// values are taken together, after the same sample.
    HPX_CXX_CORE_EXPORT struct thread_pool_sampler_statistics
    {
        std::uint64_t samples = 0;
        std::chrono::nanoseconds total_time{0};
        std::chrono::nanoseconds max_time{0};

        /// Samples that ended after the next one was due; the sampler skips
        /// the missed ones instead of catching up.
        std::uint64_t late_samples = 0;
    };

    /// Start sampling the thread pools of the resource partitioner (those that
    /// run HPX threads) every \a interval on
    /// a separate operating system thread, bound like the runtime's service
    /// threads. With \a trace_level 1 the values of each pool (sums, longest
    /// queue, mean idle rate) are passed to hpx::tracing as counters (plots
    /// in Tracy), with 2 also the queue length and idle rate of each worker,
    /// with 0 nothing. Returns false if the sampler runs already or was not
    /// started because of an error.
    ///
    /// \throws hpx::exception with bad_parameter if \a interval is not
    ///         positive or longer than one hour, and with invalid_status if
    ///         the runtime is not running. If \a ec is not hpx::throws, it
    ///         is set to that error instead.
    ///
    /// \note The runtime calls this at startup if hpx.thread_pool_sampler
    ///       .enable is set. An invalid interval in the configuration then
    ///       leaves the sampler off, with a warning on standard error. The
    ///       runtime stops the sampler before the thread pools stop.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool start_thread_pool_sampler(
        std::chrono::microseconds interval, int trace_level = 1,
        hpx::error_code& ec = hpx::throws);

    /// Stop sampling and join the sampler's thread. Does nothing if the
    /// sampler doesn't run.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void
    stop_thread_pool_sampler() noexcept;

    /// Whether a sampler was started and not stopped since. (While a stop
    /// joins the sampler's thread, this is already false.)
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool is_thread_pool_sampler_running();

    /// The most recent sample of each thread pool. Empty if the sampler
    /// doesn't run or hasn't taken a sample yet.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<thread_pool_sampler_sample>
    get_thread_pool_sampler_snapshot();

    /// How many samples the running sampler took and how long they took.
    /// All zero if the sampler doesn't run.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT thread_pool_sampler_statistics
    get_thread_pool_sampler_statistics();

    namespace detail {

        /// Called by the runtime with true before it suspends the thread
        /// pools and with false after it resumed them. A paused sampler
        /// waits without waking up until it is resumed or stopped. Only the
        /// runtime in this module calls it, so it is not exported.
        void set_thread_pool_sampler_paused(bool paused) noexcept;
    }    // namespace detail
}    // namespace hpx::threads
