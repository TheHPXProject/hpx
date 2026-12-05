//  Copyright (c) 2026 Hartmut Kaiser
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
#include <memory>
#include <mutex>
#include <string_view>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads::policies {

    /// The rules of the local-workrequesting-tuned-fifo scheduler: the rules
    /// for idle workers (6 to 8, see scheduling_policy) and the steal-half
    /// rule (see next_steal_half), with their numbers taken from tunable
    /// settings (see scheduler_tuning_parameters). The rules for new threads
    /// (1 to 4) are not registered, as this scheduler doesn't use them.
    HPX_CXX_CORE_EXPORT class tuned_workrequesting_rules
      : public tuned_scheduling_rules
    {
    public:
        /// the rules scheduler_base::idle_callback_with_rules is instantiated
        /// for
        using idle_rules = tuned_scheduling_rules;

        explicit tuned_workrequesting_rules(std::size_t const num_workers)
          : tuned_scheduling_rules(num_workers)
        {
        }

        /// Register the settings of the rules for idle workers and of the
        /// steal-half rule, with the values of the given configuration.
        void register_parameters(thread_queue_init_parameters const& init,
            scheduling_policy_init_parameters const& policy_init)
        {
            register_idle_parameters(init, policy_init);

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
    /// tasks as the local workrequesting scheduler does, while taking the rules
    /// that control idle backoff behavior and stealing half of a victim's
    /// tasks from tuned_workrequesting_rules. The numbers and switches of these
    /// rules are tunable settings (see scheduler_tuning_parameters), which the
    /// tuner selected with hpx.scheduler_tuner may change while the scheduler
    /// runs.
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
            this->rules_.set_tuner(create_scheduler_tuner("static"));
        }

        static constexpr std::string_view get_scheduler_name() noexcept
        {
            return "local_workrequesting_tuned_scheduler";
        }

        /// Replace the tuner that decides the values of the tunable settings
        /// (see hpx.scheduler_tuner). Called before the workers start.
        void set_tuner(std::unique_ptr<scheduler_tuner> tuner)
        {
            this->rules_.set_tuner(HPX_MOVE(tuner));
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
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>

#endif
