//  Copyright (c) 2026 Shivansh Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file local_workrequesting_tuned_scheduler.hpp
/// \brief The local workrequesting scheduler with tunable rules
///        (local-workrequesting-tuned-fifo).

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_WORK_REQUESTING_SCHEDULERS)

#include <hpx/assert.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/schedulers/local_workrequesting_scheduler.hpp>
#include <hpx/schedulers/lockfree_queue_backends.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <mutex>
#include <string_view>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads::policies {

    /// The rules of the local workrequesting scheduler with tunable settings
    /// and a tuner (see tuned_scheduling_rules): the rules of scheduling_policy
    /// and the steal-half rule (see next_steal_half), with their numbers taken
    /// from tunable settings (see scheduler_tuning_parameters). They also count
    /// what becomes of the steal requests.
    HPX_CXX_CORE_EXPORT class tuned_workrequesting_rules
      : public tuned_scheduling_rules
    {
    public:
        /// the rules scheduler_base::idle_callback_with_rules is instantiated
        /// for
        using idle_rules = tuned_scheduling_rules;

        /// the scheduler wakes up single workers (see wake_for_small) for
        /// small threads, steal requests and their answers
        static constexpr bool tunes_wake = true;

        explicit tuned_workrequesting_rules(std::size_t const num_workers)
          : tuned_scheduling_rules(num_workers)
        {
        }

        /// The worker sent a new steal request.
        void on_request_sent(std::size_t const worker) const noexcept
        {
            count(worker, scheduler_counter::steal_request_sent);
        }

        /// The worker answered a steal request with the given number of tasks.
        void on_request_answered(
            std::size_t const worker, std::uint32_t const tasks) const noexcept
        {
            count(worker, scheduler_counter::steal_request_answered);
            count(worker, scheduler_counter::steal_tasks_sent, tasks);
        }

        /// The worker passed on a steal request (or restarted its own one).
        void on_request_forwarded(std::size_t const worker) const noexcept
        {
            count(worker, scheduler_counter::steal_request_forwarded);
        }

        /// The worker got its own steal request back and has no work.
        void on_request_failed(std::size_t const worker) const noexcept
        {
            count(worker, scheduler_counter::steal_request_failed);
        }

        /// The worker got its own steal request back, but has work by now.
        void on_request_withdrawn(std::size_t const worker) const noexcept
        {
            count(worker, scheduler_counter::steal_request_withdrawn);
        }

        /// The worker sent or passed on a steal request to a sleeping worker
        /// and woke it up for it.
        void on_request_woke_sleeper(std::size_t const worker) const noexcept
        {
            count(worker, scheduler_counter::steal_request_woke_sleeper);
        }

        /// The worker received the answer to its steal request.
        void on_tasks_received(
            std::size_t const worker, std::uint32_t const tasks) const noexcept
        {
            count(worker, scheduler_counter::steal_answers_received);
            count(worker, scheduler_counter::steal_tasks_received, tasks);
        }

        /// Register the settings of the rules of scheduling_policy and of the
        /// steal-half rule, with the values of the given configuration.
        void register_parameters(thread_queue_init_parameters const& init,
            scheduling_policy_init_parameters const& policy_init)
        {
            tuned_scheduling_rules::register_parameters(init, policy_init);

            constexpr bool per_worker = true;
            auto& params = parameters();
            steal_adaptive_interval_ =
                params.add("hpx.scheduler_policy.steal_adaptive_interval", 1u,
                    65535u, per_worker, policy_init.steal_adaptive_interval_);
            steal_half_enable_ratio_ =
                params.add("hpx.scheduler_policy.steal_half_enable_ratio", 0.0f,
                    100.0f, per_worker, policy_init.steal_half_enable_ratio_);
            steal_half_disable_ratio_ = params.add(
                "hpx.scheduler_policy.steal_half_disable_ratio", 0.0f, 100.0f,
                per_worker, policy_init.steal_half_disable_ratio_);
        }

        /// The numbers of the steal-half rule of the given worker, as the
        /// tuner currently has them.
        [[nodiscard]] steal_half_settings steal_half_for(
            std::size_t const worker) const noexcept
        {
            HPX_ASSERT(
                steal_adaptive_interval_ != scheduler_tuning_parameters::npos);
            auto const& params = parameters();
            return {params.get<std::uint32_t>(worker, steal_adaptive_interval_),
                params.get<float>(worker, steal_half_enable_ratio_),
                params.get<float>(worker, steal_half_disable_ratio_)};
        }

    private:
        std::size_t steal_adaptive_interval_ =
            scheduler_tuning_parameters::npos;
        std::size_t steal_half_enable_ratio_ =
            scheduler_tuning_parameters::npos;
        std::size_t steal_half_disable_ratio_ =
            scheduler_tuning_parameters::npos;
    };

    /// The local workrequesting scheduler with tunable rules
    /// (local-workrequesting-tuned-fifo). It places, queues, and requests
    /// tasks as the local workrequesting scheduler does, but takes the rules
    /// that decide whom to wake up, what an idle worker does and whether it
    /// steals half of a victim's tasks from tuned_workrequesting_rules. The
    /// numbers and switches of these rules are tunable settings (see
    /// scheduler_tuning_parameters), which the tuner selected with
    /// hpx.scheduler_tuner may change while the scheduler runs.
    HPX_CXX_CORE_EXPORT template <typename Mutex = std::mutex,
        typename PendingQueuing = lockfree_fifo,
        typename StagedQueuing = concurrentqueue_fifo,
        typename TerminatedQueuing =
            default_local_workrequesting_scheduler_terminated_queue>
    class local_workrequesting_tuned_scheduler final
      : public local_workrequesting_scheduler<Mutex, PendingQueuing,
            StagedQueuing, TerminatedQueuing, tuned_workrequesting_rules>
    {
    public:
        using base_type = local_workrequesting_scheduler<Mutex, PendingQueuing,
            StagedQueuing, TerminatedQueuing, tuned_workrequesting_rules>;

        // the parameters of the local workrequesting scheduler, and the
        // values the settings of the rules start with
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

        explicit local_workrequesting_tuned_scheduler(
            init_parameter_type const& init,
            bool const deferred_initialization = true)
          : base_type(init, deferred_initialization)
        {
            this->rules_.register_parameters(
                this->thread_queue_init_, init.policy_init_);
            driver_.set_tuner(create_scheduler_tuner("static"));
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            // rule 1a of scheduling_policy, fixed while the scheduler runs
            this->set_wake_one_unsized(init.policy_init_.wake_one_unsized_);
#endif
        }

        static constexpr std::string_view get_scheduler_name() noexcept
        {
            return "local_workrequesting_tuned_scheduler";
        }

        /// Replace the tuner that decides the values of the tunable settings
        /// (see hpx.scheduler_tuner). Called before the workers start.
        void set_tuner(std::unique_ptr<scheduler_tuner> tuner)
        {
            driver_.set_tuner(HPX_MOVE(tuner));
        }

        /// The tuner of this scheduler (hpx.scheduler_tuner).
        [[nodiscard]] scheduler_tuner const* get_tuner() const noexcept
        {
            return this->rules_.tuner();
        }

        /// The tuner of this scheduler (hpx.scheduler_tuner).
        [[nodiscard]] scheduler_tuner const* find_tuner()
            const noexcept override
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
        scheduler_tuner_driver driver_{
            *this, this->rules_, "local_workrequesting_tuned_scheduler"};
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>

#endif
