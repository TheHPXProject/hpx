//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The schedulers with tunable settings are created here, apart from the
// other schedulers, so that their code doesn't change where the code for the
// other schedulers is placed.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/runtime_configuration.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/thread_pools.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/threadmanager.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace hpx::threads {

    namespace detail {

        // defined in threadmanager.cpp
        void check_num_high_priority_queues(
            std::size_t num_threads, std::size_t num_high_priority_queues);
    }    // namespace detail

    namespace {

        // a task size given by its name (see get_task_size_name)
        threads::task_size get_task_size_entry(
            util::runtime_configuration const& cfg, char const* key,
            threads::task_size const default_size)
        {
            std::string const value = hpx::util::get_entry_as<std::string>(
                cfg, key, threads::get_task_size_name(default_size));
            for (threads::task_size const size : {threads::task_size::unknown,
                     threads::task_size::nano, threads::task_size::small_,
                     threads::task_size::medium, threads::task_size::large})
            {
                if (value == threads::get_task_size_name(size))
                {
                    return size;
                }
            }
            HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                "threadmanager::get_scheduling_policy_init_parameters",
                "invalid value of {}: '{}' (expected unknown, nano, small, "
                "medium or large)",
                key, value);
        }

        // The tuner hpx.scheduler_tuner of the given pool. It reads its own
        // entries (hpx.scheduler_tuner.<key>) from the runtime configuration
        // while it is created; it gets the name of its pool to tell pools
        // apart.
        std::unique_ptr<policies::scheduler_tuner> create_tuner(
            util::runtime_configuration const& cfg,
            std::string const& pool_name)
        {
            policies::scheduler_tuner_context context;
            context.pool_name = pool_name;
            context.lookup = [&cfg](std::string_view const key,
                                 std::string_view const default_value) {
                return hpx::util::get_entry_as<std::string>(cfg,
                    "hpx.scheduler_tuner." + std::string(key),
                    std::string(default_value));
            };
            return policies::create_scheduler_tuner(
                hpx::util::get_entry_as<std::string>(
                    cfg, "hpx.scheduler_tuner", "static"),
                context);
        }
    }    // namespace

    policies::scheduling_policy_init_parameters
    threadmanager::get_scheduling_policy_init_parameters() const
    {
        // the switches and numbers of the rules of scheduling_policy
        policies::scheduling_policy_init_parameters policy_init;
        policy_init.wake_one_max_size_ = get_task_size_entry(rtcfg_,
            "hpx.scheduler_policy.wake_one_max_size",
            policy_init.wake_one_max_size_);
        policy_init.wake_target_only_ =
            hpx::util::get_entry_as<int>(rtcfg_,
                "hpx.scheduler_policy.wake_target_only",
                policy_init.wake_target_only_) != 0;
        policy_init.wake_if_nobody_spins_ =
            hpx::util::get_entry_as<int>(rtcfg_,
                "hpx.scheduler_policy.wake_if_nobody_spins",
                policy_init.wake_if_nobody_spins_) != 0;
        policy_init.wake_one_unless_placed_by_caller_ =
            hpx::util::get_entry_as<int>(rtcfg_,
                "hpx.scheduler_policy.wake_one_unless_placed_by_caller",
                policy_init.wake_one_unless_placed_by_caller_) != 0;
        policy_init.free_pass_after_wake_ =
            hpx::util::get_entry_as<int>(rtcfg_,
                "hpx.scheduler_policy.free_pass_after_wake",
                policy_init.free_pass_after_wake_) != 0;
        policy_init.idle_backoff_spin_round_pauses_ =
            hpx::util::get_entry_as<std::uint32_t>(rtcfg_,
                "hpx.idle_backoff_spin_round_pauses",
                policy_init.idle_backoff_spin_round_pauses_);

        // the steal-half rule of the work-requesting scheduler (values out of
        // range are clamped when the settings are registered)
        policy_init.steal_adaptive_interval_ =
            hpx::util::get_entry_as<std::uint32_t>(rtcfg_,
                "hpx.scheduler_policy.steal_adaptive_interval",
                policy_init.steal_adaptive_interval_);
        policy_init.steal_half_enable_ratio_ =
            static_cast<float>(hpx::util::get_entry_as<double>(rtcfg_,
                "hpx.scheduler_policy.steal_half_enable_ratio",
                static_cast<double>(policy_init.steal_half_enable_ratio_)));
        policy_init.steal_half_disable_ratio_ =
            static_cast<float>(hpx::util::get_entry_as<double>(rtcfg_,
                "hpx.scheduler_policy.steal_half_disable_ratio",
                static_cast<double>(policy_init.steal_half_disable_ratio_)));
        return policy_init;
    }

    void threadmanager::create_scheduler_local_priority_tuned_fifo(
        thread_pool_init_parameters const& thread_pool_init,
        policies::thread_queue_init_parameters const& thread_queue_init,
        std::size_t const numa_sensitive)
    {
        // set parameters for scheduler and pool instantiation and perform
        // compatibility checks
        std::size_t const num_high_priority_queues =
            hpx::util::get_entry_as<std::size_t>(rtcfg_,
                "hpx.thread_queue.high_priority_queues",
                thread_pool_init.num_threads_);

        detail::check_num_high_priority_queues(
            thread_pool_init.num_threads_, num_high_priority_queues);

        // instantiate the scheduler
        using local_sched_type =
            hpx::threads::policies::local_priority_tuned_scheduler<>;

        local_sched_type::init_parameter_type init(
            local_sched_type::base_type::init_parameter_type(
                thread_pool_init.num_threads_, thread_pool_init.affinity_data_,
                num_high_priority_queues, thread_queue_init,
                "core-local_priority_tuned_scheduler",
                static_cast<policies::numa_sensitive_mode>(numa_sensitive)),
            get_scheduling_policy_init_parameters());

        auto sched = std::make_unique<local_sched_type>(init);
        sched->set_tuner(create_tuner(rtcfg_, thread_pool_init.name_));

        auto const full_mask =
            hpx::resource::get_partitioner().get_pool_pus_mask(
                thread_pool_init.name_);

        // set the default scheduler flags
        sched->set_scheduler_mode(thread_pool_init.mode_, full_mask);

        // conditionally set/unset this flag
        sched->update_scheduler_mode(
            policies::scheduler_mode::enable_stealing_numa, numa_sensitive != 2,
            full_mask);

        // instantiate the pool
        std::unique_ptr<thread_pool_base> pool = std::make_unique<
            hpx::threads::detail::scheduled_thread_pool<local_sched_type>>(
            HPX_MOVE(sched), thread_pool_init);
        pools_.push_back(HPX_MOVE(pool));
    }

    void threadmanager::create_scheduler_local_workrequesting_tuned_fifo(
        [[maybe_unused]] thread_pool_init_parameters const& thread_pool_init,
        [[maybe_unused]] policies::thread_queue_init_parameters const&
            thread_queue_init,
        [[maybe_unused]] std::size_t const numa_sensitive)
    {
#if defined(HPX_HAVE_WORK_REQUESTING_SCHEDULERS)
        // set parameters for scheduler and pool instantiation and perform
        // compatibility checks
        std::size_t const num_high_priority_queues =
            hpx::util::get_entry_as<std::size_t>(rtcfg_,
                "hpx.thread_queue.high_priority_queues",
                thread_pool_init.num_threads_);

        detail::check_num_high_priority_queues(
            thread_pool_init.num_threads_, num_high_priority_queues);

        // instantiate the scheduler
        using local_sched_type =
            hpx::threads::policies::local_workrequesting_tuned_scheduler<>;

        local_sched_type::init_parameter_type init(
            local_sched_type::base_type::init_parameter_type(
                thread_pool_init.num_threads_, thread_pool_init.affinity_data_,
                num_high_priority_queues, thread_queue_init,
                "core-local_workrequesting_tuned_scheduler-fifo",
                static_cast<policies::numa_sensitive_mode>(numa_sensitive)),
            get_scheduling_policy_init_parameters());

        auto sched = std::make_unique<local_sched_type>(init);
        sched->set_tuner(create_tuner(rtcfg_, thread_pool_init.name_));

        auto const full_mask =
            hpx::resource::get_partitioner().get_pool_pus_mask(
                thread_pool_init.name_);

        // set the default scheduler flags
        sched->set_scheduler_mode(thread_pool_init.mode_, full_mask);

        // conditionally set/unset this flag
        sched->update_scheduler_mode(
            policies::scheduler_mode::enable_stealing_numa, numa_sensitive != 2,
            full_mask);

        // instantiate the pool
        std::unique_ptr<thread_pool_base> pool = std::make_unique<
            hpx::threads::detail::scheduled_thread_pool<local_sched_type>>(
            HPX_MOVE(sched), thread_pool_init);
        pools_.push_back(HPX_MOVE(pool));
#else
        throw hpx::detail::command_line_error(
            "Command line option --hpx:queuing=local-workrequesting-tuned-fifo "
            "is not configured in this build. Please make sure "
            "HPX_WITH_WORK_REQUESTING_SCHEDULERS is set to ON");
#endif
    }
}    // namespace hpx::threads
