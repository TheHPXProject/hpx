//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file scheduler_tuner_driver.hpp
/// \brief Runs the updates of the tuner of a scheduler.

#pragma once

#include <hpx/config.hpp>
#include <hpx/threading_base/scheduler_base.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduling_policy.hpp>
#include <hpx/threading_base/thread_queue_init_parameters.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <memory>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads::policies {

    /// Runs the updates of the tuner of a scheduler that uses
    /// tuned_scheduling_rules (or rules derived from them). A member of that
    /// scheduler, destroyed before the rules.
    ///
    /// The tuner sees the counters every update period (see
    /// scheduler_tuner::update). The update runs as a polling function of the
    /// scheduler (see scheduler_base::add_polling_function), registered while a
    /// tuner with an update period is set: every worker calls it in every round
    /// of its scheduling loop, each looks at the clock only every
    /// tuner_check_interval calls (the workers' checks spread over the
    /// interval), and the first to find the period passed runs the update on
    /// its own OS thread. So the tuner has no thread or timer of its own, and
    /// nothing wakes a sleeping worker for it. An idle pool still
    /// gets updates: a worker sleeps at most for its backoff period (see
    /// hpx.max_idle_backoff_time) and polls again when it wakes up, so updates
    /// may come late but don't stop. They stop only while the pool is
    /// suspended or stopped. Under long-running tasks a worker polls only
    /// between tasks, so updates may also come later than the period.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT scheduler_tuner_driver
    {
    public:
        /// The name of the scheduler is used in error messages.
        scheduler_tuner_driver(scheduler_base& scheduler,
            tuned_scheduling_rules& rules, char const* name) noexcept;

        // the workers have exited by now: no update runs anymore. Lets a tuner
        // with an update period see the counters once more (see
        // scheduler_tuner::finish).
        ~scheduler_tuner_driver();

        scheduler_tuner_driver(scheduler_tuner_driver const&) = delete;
        scheduler_tuner_driver(scheduler_tuner_driver&&) = delete;
        scheduler_tuner_driver& operator=(
            scheduler_tuner_driver const&) = delete;
        scheduler_tuner_driver& operator=(scheduler_tuner_driver&&) = delete;

        /// Replace the tuner of the rules. Called before the workers start, the
        /// first time once the rules have registered their settings.
        void set_tuner(std::unique_ptr<scheduler_tuner> tuner);

        /// Make the workers that may poll the network (hpx.polling_workers,
        /// see scheduler_base::set_polling_workers) a tunable setting of the
        /// rules: 0 for all workers, k for up to k by load (load=k). The
        /// first N workers (fixed) are only chosen in the configuration,
        /// which the setting keeps until a tuner changes it. Only the
        /// workers that do background work can hold the role
        /// (hpx.max_background_threads), at least one is allowed. Lets the
        /// tuner see the role (the polling-rule part). Called once, after the
        /// rules have registered their settings and before the first
        /// set_tuner.
        void set_up_polling_workers(
            thread_queue_init_parameters const& init, std::size_t num_workers);

    private:
        static detail::polling_status poll(void* context) noexcept;

        [[nodiscard]] std::int64_t deadline_after(
            std::int64_t now) const noexcept;

        void update_if_due() noexcept;

        // where the countdown of a worker's calls starts at its first call:
        // spread over the interval, so that the workers don't all look at
        // the clock in the same round (of tasks of about the same length)
        [[nodiscard]] std::uint32_t first_countdown() noexcept;

        // The largest size of new threads that wake up at most one worker
        // (hpx.scheduler_policy.wake_one_max_size) is read where a thread is
        // created, also outside of the scheduler (see
        // scheduler_base::wakes_up_for), so the scheduler keeps a copy. It is
        // set again from the setting whenever the tuner may have changed it:
        // after its attach and after each of its updates. Nothing to do if
        // the rules don't have the setting.
        void sync_wake_one_max_size() noexcept;

        // The workers that may poll the network (hpx.polling_workers) are
        // chosen in the scheduler, which the scheduling loop and the
        // parcelports ask. Chosen again from the setting whenever the tuner
        // changed it: after its attach and after each of its updates, so that
        // a choice the setting can't express (the first N workers) stays
        // until a tuner picks another one. Nothing to do before
        // set_up_polling_workers.
        void sync_polling_workers() noexcept;

        scheduler_base& scheduler_;
        tuned_scheduling_rules& rules_;
        char const* name_;

        detail::polling_function const polling_{&poll, nullptr, this};
        std::int64_t period_ticks_ = 0;

        // the calls between the first checks of two workers that start one
        // after the other (see first_countdown)
        std::uint32_t countdown_step_ = 1;

        // Every worker reads next_update when it looks at the clock, and it
        // is written once per period, so it is on a cache line of its own,
        // apart from the scheduler's data around the driver. The driver
        // exists once per scheduler, so aligning it costs nothing.
        struct update_state
        {
            std::atomic<bool> updating{false};
            std::atomic<std::int64_t> next_update{0};

            // the start of the next worker's countdown (see first_countdown)
            std::atomic<std::uint32_t> next_countdown{0};
        };
        util::aligned_line_data<update_state> state_;

        // the index of hpx.scheduler_policy.wake_one_max_size, found once the
        // rules have registered their settings (at the first set_tuner)
        std::size_t wake_one_max_size_ = scheduler_tuning_parameters::npos;

        // the index of hpx.polling_workers (see set_up_polling_workers), and
        // the value chosen last (see sync_polling_workers), read and written
        // only by the worker that updates the tuner, or before the workers
        // start
        std::size_t polling_workers_ = scheduler_tuning_parameters::npos;
        std::uint32_t polling_workers_synced_ = 0;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
