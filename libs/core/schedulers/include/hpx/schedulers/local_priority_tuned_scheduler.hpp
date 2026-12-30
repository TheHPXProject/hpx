//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file local_priority_tuned_scheduler.hpp
/// \brief The local priority queue scheduler with tunable rules
///        (local-priority-tuned-fifo).

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/schedulers/local_priority_queue_scheduler.hpp>
#include <hpx/schedulers/lockfree_queue_backends.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <string_view>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads::policies {

    /// The local priority queue scheduler with tunable rules
    /// (local-priority-tuned-fifo). It places, queues and steals threads as the
    /// local priority queue scheduler does, but takes the rules that decide
    /// whom to wake up for new threads and what an idle worker does from
    /// scheduling_policy. The numbers and switches of these rules are
    /// tunable settings (see scheduler_tuning_parameters), which the tuner
    /// selected with hpx.scheduler_tuner may change while the scheduler runs.
    /// With the default settings and tuner ("static") it decides as the local
    /// priority queue scheduler does.
    ///
    /// The settings start with the values of init_parameter: those of the
    /// local priority queue scheduler and scheduling_policy_init_parameters,
    /// which only this scheduler reads.
    HPX_CXX_CORE_EXPORT template <typename Mutex = std::mutex,
        typename PendingQueuing = lockfree_fifo,
        typename StagedQueuing = concurrentqueue_fifo,
        typename TerminatedQueuing =
            default_local_priority_queue_scheduler_terminated_queue>
    class local_priority_tuned_scheduler final
      : public local_priority_queue_scheduler<Mutex, PendingQueuing,
            StagedQueuing, TerminatedQueuing, tuned_scheduling_rules>
    {
    public:
        using base_type = local_priority_queue_scheduler<Mutex, PendingQueuing,
            StagedQueuing, TerminatedQueuing, tuned_scheduling_rules>;

        /// Initial parameters for the tuned local priority scheduler.
        struct init_parameter : base_type::init_parameter_type
        {
            init_parameter(base_type::init_parameter_type const& init,
                scheduling_policy_init_parameters const& policy_init =
                    scheduling_policy_init_parameters{}) noexcept
              : base_type::init_parameter_type(init)
              , policy_init_(policy_init)
            {
            }

            scheduling_policy_init_parameters policy_init_;
        };
        using init_parameter_type = init_parameter;

        explicit local_priority_tuned_scheduler(init_parameter_type const& init,
            bool const deferred_initialization = true)
          : base_type(init, deferred_initialization)
        {
            this->rules_.register_parameters(
                this->thread_queue_init_, init.policy_init_);
            wake_one_max_size_id_ = this->rules_.parameters().find(
                "hpx.scheduler_policy.wake_one_max_size");
            HPX_ASSERT(
                wake_one_max_size_id_ != scheduler_tuning_parameters::npos);

            // the workers that may poll the network: 0 for all of them, k for
            // up to k by load (load=k); the first N workers (fixed) are only
            // chosen in the configuration, which the setting keeps until a
            // tuner changes it. Only the workers that do background work can
            // hold the role (hpx.max_background_threads), at least 1 is
            // allowed
            std::uint32_t const max_holders = static_cast<std::uint32_t>(
                std::clamp((std::min) (init.num_queues_,
                               this->thread_queue_init_.background_workers_),
                    std::size_t(1),
                    static_cast<std::size_t>(
                        (std::numeric_limits<std::uint32_t>::max)())));
            polling_workers_synced_ =
                this->thread_queue_init_.polling_workers_ ==
                    polling_workers::load ?
                static_cast<std::uint32_t>(
                    (std::min) (this->thread_queue_init_.polling_count_,
                        std::size_t(max_holders))) :
                0;
            polling_workers_id_ = this->rules_.parameters().add(
                "hpx.polling_workers", std::uint32_t(0), max_holders,
                /*per_worker*/ false, polling_workers_synced_);

            // a configured load=k with more holders than allowed starts at
            // the most allowed: the role and the setting agree from the start
            if (polling_workers_synced_ != 0)
            {
                this->set_polling_workers(
                    polling_workers::load, polling_workers_synced_);
            }

            // the tuner may decide the holders from how often they poll and
            // how often the role is empty (the polling-rule part)
            this->rules_.watch_polling_role(
                this->get_polling_role_word(),
                [](void const* scheduler) noexcept {
                    return static_cast<scheduler_base const*>(scheduler)
                        ->get_polling_role_polls();
                },
                static_cast<scheduler_base const*>(this));
            this->rules_.set_tuner(create_scheduler_tuner("static"));
            sync_wake_one_max_size();
            sync_polling_workers();
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            // rule 1a of scheduling_policy, fixed while the scheduler runs
            this->set_wake_one_unsized(init.policy_init_.wake_one_unsized_);
#endif
        }

        static std::string_view get_scheduler_name()
        {
            return "local_priority_tuned_scheduler";
        }

        local_priority_tuned_scheduler(
            local_priority_tuned_scheduler const&) = delete;
        local_priority_tuned_scheduler(
            local_priority_tuned_scheduler&&) = delete;
        local_priority_tuned_scheduler& operator=(
            local_priority_tuned_scheduler const&) = delete;
        local_priority_tuned_scheduler& operator=(
            local_priority_tuned_scheduler&&) = delete;

        // the workers have exited by now: no update runs anymore
        ~local_priority_tuned_scheduler() override
        {
            this->remove_polling_function(&tuner_polling_);
        }

        /// Replace the tuner that decides the values of the tunable settings
        /// (see hpx.scheduler_tuner). Called before the workers start.
        void set_tuner(std::unique_ptr<scheduler_tuner> tuner)
        {
            this->remove_polling_function(&tuner_polling_);
            this->rules_.set_tuner(HPX_MOVE(tuner));

            // the tuner may have changed them in attach
            sync_wake_one_max_size();
            sync_polling_workers();

            // a tuner without an update period needs no updates
            auto const period = this->rules_.update_period();
            if (period.count() > 0)
            {
                // the period in ticks of the clock has to fit its range (see
                // deadline_after for the deadlines)
                using duration = std::chrono::steady_clock::duration;
                auto const longest =
                    std::chrono::duration_cast<std::chrono::milliseconds>(
                        (duration::max) () / 2);
                if (period > longest)
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "local_priority_tuned_scheduler::set_tuner",
                        "the update period of the tuner is too long: {} ms "
                        "(at most {} ms)",
                        period.count(), longest.count());
                }

                period_ticks_ = std::chrono::duration_cast<
                    std::chrono::steady_clock::duration>(period)
                                    .count();
                next_update_.store(
                    deadline_after(std::chrono::steady_clock::now()
                            .time_since_epoch()
                            .count()),
                    std::memory_order_relaxed);
                this->add_polling_function(&tuner_polling_);
            }
        }

        /// The tuner of this scheduler (hpx.scheduler_tuner).
        [[nodiscard]] scheduler_tuner const* get_tuner() const noexcept
        {
            return this->rules_.tuner();
        }

        /// The tunable settings of the rules of this scheduler.
        [[nodiscard]] scheduler_tuning_parameters&
        get_tuning_parameters() noexcept
        {
            return this->rules_.parameters();
        }
        [[nodiscard]] scheduler_tuning_parameters const& get_tuning_parameters()
            const noexcept
        {
            return this->rules_.parameters();
        }

        /// The tunable settings of the rules of this scheduler.
        [[nodiscard]] scheduler_tuning_parameters const*
        find_tuning_parameters() const noexcept override
        {
            return &this->rules_.parameters();
        }

        /// What this scheduler counted for its tuner.
        [[nodiscard]] scheduler_tuning_counters const* get_tuning_counters()
            const noexcept override
        {
            return &this->rules_.counters();
        }

    private:
        // The tuner sees the counters every update period (see
        // scheduler_tuner::update). The update runs as a polling function of
        // this scheduler (see scheduler_base::add_polling_function),
        // registered while a tuner with an update period is set: every
        // worker calls it in every round of its scheduling loop, each looks
        // at the clock only every tuner_check_interval calls, and the first
        // to find the period passed runs the update on its own OS thread. So
        // the tuner has no thread or timer of its own, and nothing wakes a
        // sleeping worker for it: while all workers sleep, or the pool is
        // suspended or stopped, the tuner waits.

        // each worker reads the clock every this many calls of the polling
        // function (a round of its scheduling loop is much shorter than a
        // clock read)
        static constexpr std::uint32_t tuner_check_interval = 64;

        static detail::polling_status poll_tuner(void* context) noexcept
        {
            // counted per OS thread, nothing shared between the workers
            static thread_local std::uint32_t calls = 0;
            if (++calls >= tuner_check_interval)
            {
                calls = 0;
                static_cast<local_priority_tuned_scheduler*>(context)
                    ->update_tuner_if_due();
            }

            // never keeps a worker from backing off
            return detail::polling_status::idle;
        }

        // The next deadline: a clock reading plus the period, or the largest
        // tick count if the sum doesn't fit (the clock doesn't promise that
        // its readings stay below any bound), which stops the updates.
        [[nodiscard]] std::int64_t deadline_after(
            std::int64_t const now) const noexcept
        {
            constexpr auto largest = (std::numeric_limits<std::int64_t>::max)();
            return now > largest - period_ticks_ ? largest :
                                                   now + period_ticks_;
        }

        void update_tuner_if_due() noexcept
        {
            std::int64_t const now =
                std::chrono::steady_clock::now().time_since_epoch().count();
            if (now < next_update_.load(std::memory_order_relaxed))
            {
                return;
            }

            // one worker runs the update, the others go on
            bool expected = false;
            if (!updating_.compare_exchange_strong(
                    expected, true, std::memory_order_acquire))
            {
                return;
            }

            // another worker may have run this update between the check
            // above and the claim (or stopped the updates)
            if (now < next_update_.load(std::memory_order_relaxed))
            {
                updating_.store(false, std::memory_order_release);
                return;
            }

            next_update_.store(deadline_after(now), std::memory_order_relaxed);
            try
            {
                this->rules_.update_tuner();
            }
            catch (...)
            {
                // an update that fails stops the updates, not the worker
                LTM_(error).format("local_priority_tuned_scheduler: the "
                                   "update of the tuner failed, no more "
                                   "updates: {}",
                    hpx::get_error_what(std::current_exception()));
                next_update_.store((std::numeric_limits<std::int64_t>::max)(),
                    std::memory_order_relaxed);
            }

            // the tuner may have changed them (also before it failed)
            sync_wake_one_max_size();
            sync_polling_workers();
            updating_.store(false, std::memory_order_release);
        }

        // The largest size of new threads that wake up at most one worker
        // (hpx.scheduler_policy.wake_one_max_size) is read where a thread is
        // created, also outside of the scheduler (see
        // scheduler_base::wakes_up_for), so it is kept there. Set again from
        // the setting whenever the tuner may have changed it: after its
        // attach and after each of its updates.
        void sync_wake_one_max_size() noexcept
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            this->set_wake_one_max_size(static_cast<threads::task_size>(
                this->rules_.parameters().template get<std::uint32_t>(
                    wake_one_max_size_id_)));
#endif
        }

        // The workers that may poll the network (hpx.polling_workers) are
        // chosen in scheduler_base, which the scheduling loop and the
        // parcelports ask. Chosen again from the setting whenever the tuner
        // changed it: after its attach and after each of its updates, so
        // that a choice the setting can't express (the first N workers)
        // stays until a tuner picks another one.
        void sync_polling_workers() noexcept
        {
            auto const value =
                this->rules_.parameters().template get<std::uint32_t>(
                    polling_workers_id_);
            if (value == polling_workers_synced_)
            {
                return;
            }
            polling_workers_synced_ = value;
            if (value == 0)
            {
                this->set_polling_workers(polling_workers::all);
            }
            else
            {
                this->set_polling_workers(polling_workers::load, value);
            }
        }

        std::size_t wake_one_max_size_id_ = scheduler_tuning_parameters::npos;
        std::size_t polling_workers_id_ = scheduler_tuning_parameters::npos;

        // the value of hpx.polling_workers chosen last (see
        // sync_polling_workers), read and written only by the worker that
        // updates the tuner, or before the workers start
        std::uint32_t polling_workers_synced_ = 0;

        detail::polling_function const tuner_polling_{
            &poll_tuner, nullptr, this};
        std::atomic<bool> updating_{false};
        std::atomic<std::int64_t> next_update_{0};
        std::int64_t period_ticks_ = 0;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
