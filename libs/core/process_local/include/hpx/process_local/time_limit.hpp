//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/process_local/time_limit.hpp
/// \page hpx::process::time_limit
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/process_local/process_group.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#endif

namespace hpx::process {

    /// Stops a \a hpx::process::process_group once it has run longer than
    /// its time limit, as the timeout command does (timeout -k): on POSIX
    /// systems the group gets SIGTERM at the limit, and SIGKILL if anything
    /// of it still runs after the grace period; on Windows its job object
    /// is terminated at the limit, which ends all of it at once. A thread of
    /// its own watches the time (no HPX runtime is needed).
    ///
    /// The usual order: start the child in the group, construct the time
    /// limit, take the child's output, wait for the child with
    /// \a hpx::process::wait_until_exited, call \a finish, and only then
    /// collect the child with \a hpx::process::wait_for_exit (on POSIX
    /// systems the group can only be signaled safely until then).
    HPX_CXX_CORE_EXPORT class time_limit
    {
    public:
        using duration = std::chrono::steady_clock::duration;

        /// \param group The group to stop (it has to outlive the time limit).
        /// \param limit How long the group may run, in any unit (zero or
        ///              less: it is stopped at once; a very long one, of more
        ///              than ten years, is never reached).
        /// \param grace How long the group has to end after it was
        ///              terminated, before it is killed (on Windows, where
        ///              terminating the group ends it at once, there is no
        ///              grace period).
        template <typename Rep, typename Period>
        time_limit(process_group const& group,
            std::chrono::duration<Rep, Period> const& limit,
            duration grace = std::chrono::seconds(10))
          : time_limit(group, bounded(limit), grace, bounded_tag{})
        {
        }

        /// Calls \a finish.
        HPX_CORE_EXPORT ~time_limit();

        time_limit(time_limit const&) = delete;
        time_limit& operator=(time_limit const&) = delete;

        /// Whether the limit was reached (and the group was terminated).
        [[nodiscard]] HPX_CORE_EXPORT bool expired() const noexcept;

        /// Whether the group was terminated at the limit and the grace
        /// period is over (or nothing of the group ran any more): what
        /// still holds the child's output open then left the group, and the
        /// output can be taken as it is.
        [[nodiscard]] HPX_CORE_EXPORT bool grace_over() const noexcept;

        /// No more stopping (except what a stop already started, which is
        /// finished; the grace period ends early): to be called once the
        /// child has exited. Returns whether the limit was reached, also if
        /// the child ended on its own after the limit, before the group was
        /// terminated.
        HPX_CORE_EXPORT bool finish();

    private:
        struct bounded_tag
        {
        };

        // the limit at most ten years (more is none in practice, and the
        // clock's time points could overflow), and no less than zero, in
        // the clock's unit; compared and converted in double, which doesn't
        // overflow, whatever the unit
        template <typename Rep, typename Period>
        static duration bounded(
            std::chrono::duration<Rep, Period> const& limit) noexcept
        {
            std::chrono::duration<double> const wanted(limit);
            std::chrono::duration<double> const longest(
                std::chrono::hours(24 * 365 * 10));
            if (wanted <= std::chrono::duration<double>::zero())
                return duration::zero();
            return std::chrono::duration_cast<duration>(
                (std::min) (wanted, longest));
        }

        HPX_CORE_EXPORT time_limit(process_group const& group, duration limit,
            duration grace, bounded_tag);

        void watch(process_group const& group, duration grace);

        std::chrono::steady_clock::time_point deadline_;
        std::mutex mtx_;
        std::condition_variable cv_;
        bool done_ = false;
        std::atomic<bool> expired_{false};
        std::atomic<bool> grace_over_{false};
        std::thread thread_;
    };
}    // namespace hpx::process
