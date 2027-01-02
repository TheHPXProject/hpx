//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file scheduling_policy.hpp
/// \brief The rules that decide when a scheduler wakes up a worker and what
///        an idle worker does, apart from the scheduler that applies them.

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>
#include <hpx/threading_base/thread_queue_init_parameters.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <memory>
#endif

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
// The rules of a scheduler
//
// This is an overview of the rules, by the numbers used in the comments of
// this file. The scheduler supplies the facts and carries out the decisions.
// Each rule names the setting that controls it, with its default in
// parentheses.
//
// Two sets of rules: fixed_scheduling_rules, used by the local priority queue
// scheduler, has the settings of rules 1 to 4 and 8 and the pauses of rule 7
// built in (rule 1 for nano and small threads, rule 2 always waking only the
// target), and scheduling_policy, used by the local-priority-tuned-fifo
// scheduler, reads them where it decides from tunable settings (see
// scheduler_tuning_parameters), which a tuner may change while the scheduler
// runs. Only that scheduler reads these settings from the configuration (see
// scheduling_policy_init_parameters); its defaults apply rules 1 to 4 to
// threads of every size, to unsized threads (rule 1a) and to threads made
// pending again (rule 1b), and let rule 2 wake another worker for threads
// larger than small. With hpx.scheduler_policy.wake_one_max_size=small,
// wake_one_unsized=0 and wake_target_only_max_size=large it decides as the
// local priority queue scheduler does for new threads. A setting is either
// per worker, or holds for the whole pool.
//
// New threads (wakes_one_for, wake_for_small)
//
//    Only schedulers that wake up workers for nano and small threads
//    themselves use these rules (see scheduler_base::wakes_up_for). Threads
//    with a priority other than normal or default wake up workers as before.
//
//    1. A new thread up to a given size wakes up at most one worker. Larger
//       threads wake up workers as before, and rules 2 to 4 don't apply to
//       them. The size unknown turns these rules off.
//       hpx.scheduler_policy.wake_one_max_size (large; small in the local
//       priority queue scheduler), pool
//
//    1a. Unsized threads are handled as those up to that size. Otherwise
//       they wake up workers as before. Only the local-priority-tuned-fifo
//       scheduler reads this setting; the local priority queue scheduler
//       handles unsized threads as before.
//       hpx.scheduler_policy.wake_one_unsized (1), pool
//
//    1b. A thread made pending again (resumed, see set_thread_state) is
//       handled as a new one of its size, queued where schedule_thread puts
//       it (the local-priority-tuned-fifo scheduler only; see
//       scheduler_base::schedule_thread_and_wake). Rule 1a applies to it.
//
//    2. A thread queued for another worker wakes up only that one, and only
//       if it sleeps: if it is awake, it will find the thread. A thread
//       larger than a given size wakes up one other sleeping worker instead
//       if the target is awake: the target may be busy for a while, and the
//       thread is worth stealing (the local-priority-tuned-fifo scheduler
//       only).
//       hpx.scheduler_policy.wake_target_only (1), pool
//       hpx.scheduler_policy.wake_target_only_max_size (small), pool
//
//    A worker runs the threads it queued for itself once it is done with its
//    current one, which may take long. So it wakes up one sleeping worker if
//    rule 3 or 4 holds, and nobody otherwise:
//
//    3. No idle worker spins that would find the thread.
//       hpx.scheduler_policy.wake_if_nobody_spins (1), pool
//
//    4. Round-robin or NUMA placement put the thread there, as opposed to its
//       creator: it may belong to a caller that waits for it without
//       yielding.
//       hpx.scheduler_policy.wake_one_unless_placed_by_caller (1), pool
//
//    5. Placement itself is not decided here: the scheduler keeps it. A
//       thread without a hint goes to the next worker in round-robin order,
//       which may be the caller (see rule 4).
//
// Idle workers (idle_step_for, free_pass_after_wake, idle_sentinel)
//
//    Rules 6, 7 and 9 hold for all schedulers, rule 8 for those with early
//    minima. scheduler_base applies them with the configured values (see
//    scheduler_base::idle_step_for); the local-priority-tuned-fifo scheduler
//    takes them from scheduling_policy.
//
//    6. The backoff period of an idle worker doubles with every period
//       without work, starting at 1 us, up to a maximum.
//       hpx.max_idle_backoff_time (1000 us), per worker
//
//    7. A period shorter than a minimum is spent spinning instead of sleeping,
//       since a timed wait can't be that short. A spinning worker counts
//       rounds of pause instructions, and it looks at its own queues every
//       round and at the queues it steals from every given interval. With a
//       minimum of 1 us or less nothing is spun, and the worker sleeps for
//       the maximum period right away instead of through the short periods,
//       each of which would be a timed wait of its own.
//       hpx.min_idle_backoff_time (50 us), per worker
//       hpx.idle_backoff_spin_round_pauses (16), per worker
//       hpx.idle_backoff_steal_check_interval (8 us), per worker
//       In fast idle mode a worker takes each step after the empty rounds of
//       its scheduling loop it ran before every step until now, or, with a
//       scale, after rounds that last about as long as the step times the
//       scale.
//       hpx.idle_backoff_rounds_scale (0: no scale), per worker
//
//    8. A worker woken up by a notification may steal once without the early
//       minima of the scheduler.
//       hpx.scheduler_policy.free_pass_after_wake (1), pool
//
//    9. An idle worker that would sleep spins through the period as the
//       sentinel if no other worker of the pool does. Only the
//       local-priority-tuned-fifo scheduler can turn this off.
//       hpx.scheduler_policy.idle_sentinel (1), pool

namespace hpx::threads::policies {

    /// What a scheduler does after it queued a new nano or small thread
    /// (see scheduling_policy::wake_for_small).
    HPX_CXX_CORE_EXPORT enum class wake_action : std::uint8_t {
        /// nothing, the calling worker runs the thread once it is done with
        /// its current one
        none = 0,

        /// wake up the worker the thread was queued for if that one sleeps
        target_if_sleeping = 1,

        /// wake up one sleeping worker
        one = 2,

        /// as for threads of other sizes (scheduler_base::do_some_work)
        all = 3,

        /// wake up the worker the thread was queued for if that one sleeps,
        /// otherwise one other sleeping worker
        target_or_one = 4
    };

    /// What an idle worker does for one backoff period (see
    /// scheduling_policy::idle_step_for).
    HPX_CXX_CORE_EXPORT struct idle_step
    {
        /// the backoff period
        std::chrono::microseconds period;

        /// zero: sleep for the period (unless woken up); otherwise spin for
        /// this many rounds, or until there is work
        std::uint64_t spin_rounds;

        /// the pause instructions per spin round
        std::uint32_t pauses_per_round;

        /// look at the queues to steal from every this many spin rounds
        ///
        /// Both are given also for a period to sleep, for a worker that
        /// becomes the sentinel and spins through it instead.
        std::uint64_t steal_check_rounds;
    };

    /// The values from the configuration that the settings of
    /// scheduling_policy start with, apart from those that are in
    /// thread_queue_init_parameters (rules 6 and 7). Read when a
    /// local-priority-tuned-fifo scheduler is created and given to that one
    /// only: the local priority queue scheduler doesn't read them.
    HPX_CXX_CORE_EXPORT struct scheduling_policy_init_parameters
    {
        // rule 1 (hpx.scheduler_policy.wake_one_max_size)
        threads::task_size wake_one_max_size_ = threads::task_size::large;

        // rule 1a (hpx.scheduler_policy.wake_one_unsized)
        bool wake_one_unsized_ = true;

        // rule 2 (hpx.scheduler_policy.wake_target_only)
        bool wake_target_only_ = true;

        // rule 2 (hpx.scheduler_policy.wake_target_only_max_size)
        threads::task_size wake_target_only_max_size_ =
            threads::task_size::small_;

        // rule 3 (hpx.scheduler_policy.wake_if_nobody_spins)
        bool wake_if_nobody_spins_ = true;

        // rule 4 (hpx.scheduler_policy.wake_one_unless_placed_by_caller)
        bool wake_one_unless_placed_by_caller_ = true;

        // rule 8 (hpx.scheduler_policy.free_pass_after_wake)
        bool free_pass_after_wake_ = true;

        // rule 9 (hpx.scheduler_policy.idle_sentinel)
        bool idle_sentinel_ = true;

        // rule 7 (hpx.idle_backoff_spin_round_pauses)
        std::uint32_t idle_backoff_spin_round_pauses_ = 16;

        // rule 7 in fast idle mode (hpx.idle_backoff_rounds_scale), 0 for
        // the rounds before every step as they were
        float idle_backoff_rounds_scale_ = 0.0f;

        // rule 7 in fast idle mode: the cap of the rounds before a step in
        // microseconds, 0 for none (hpx.fast_idle_cap_time, the pool's)
        float fast_idle_cap_time_ = 0.0f;
    };

    /// The rules for new threads (2 to 4) at the defaults of their settings,
    /// used by the local priority queue scheduler. They decide as
    /// scheduling_policy::wake_for_small does at the default settings; see
    /// there for the parameters.
    HPX_CXX_CORE_EXPORT struct fixed_scheduling_rules
    {
        explicit constexpr fixed_scheduling_rules(std::size_t) noexcept {}

        // rules 6 to 8 come from the scheduler's configuration, rule 9
        // always holds (see scheduler_base::idle_callback_with_rules)
        static constexpr bool tunes_idle = false;

        // No tuner, so nothing is counted (see scheduler_tuning_counters).
        // The scheduler reports events only inside if constexpr
        // (Rules::counts), so the default scheduler's code is what it was
        // without counters; these rules have none of the event functions
        // (on_created and the others), so that a report outside of such a
        // check doesn't compile.
        static constexpr bool counts = false;

        template <typename HasSpinningWorker>
        [[nodiscard]] wake_action wake_for_small(
            thread_queue_init_parameters const&, std::size_t const target,
            std::size_t const caller, thread_priority const priority,
            threads::task_size, bool const placed_by_caller,
            HasSpinningWorker&& has_spinning_worker) const
        {
            if (priority != thread_priority::normal &&
                priority != thread_priority::default_)
            {
                return wake_action::all;
            }

            if (target != caller)
            {
                return wake_action::target_if_sleeping;
            }

            if (!placed_by_caller || !has_spinning_worker())
            {
                return wake_action::one;
            }
            return wake_action::none;
        }
    };

    /// The rules a scheduler applies when it decides whether to wake up a
    /// worker for new work and what an idle worker does next. The scheduler
    /// supplies the facts (queue lengths, whether workers spin or sleep) and
    /// carries out the decision (it keeps the queues and the sleep mask). The
    /// numbers and switches the rules use are tunable settings (see
    /// scheduler_tuning_parameters), which a tuner may change while the
    /// scheduler runs.
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT scheduling_policy
    {
    public:
        /// The pause instructions of a spin round the spin rate is measured
        /// with, and of the rounds of the schedulers that don't tune them
        /// (see scheduler_base).
        static constexpr std::uint32_t calibration_pauses_per_round = 16;

        /// Register the settings of the rules for idle workers (6 to 9), with
        /// the values of the given configuration. Done by every scheduler.
        void register_idle_parameters(scheduler_tuning_parameters& parameters,
            thread_queue_init_parameters const& init,
            scheduling_policy_init_parameters const& policy_init);

        /// Register the settings of the rules for new threads (1 to 4), with
        /// the values of the given configuration. Done only by schedulers
        /// that wake up workers for nano and small threads themselves (see
        /// scheduler_base::wakes_up_for).
        void register_wake_parameters(scheduler_tuning_parameters& parameters,
            scheduling_policy_init_parameters const& policy_init);

        /// Rule 1: new threads of this size wake up at most one worker (see
        /// wake_for_small), larger and unsized ones wake up workers as
        /// before (hpx.scheduler_policy.wake_one_max_size).
        [[nodiscard]] bool wakes_one_for(
            scheduler_tuning_parameters const& parameters,
            threads::task_size const size) const noexcept
        {
            HPX_ASSERT(wake_one_max_size_ != scheduler_tuning_parameters::npos);
            return size != threads::task_size::unknown &&
                static_cast<std::uint32_t>(size) <=
                parameters.get<std::uint32_t>(wake_one_max_size_);
        }

        /// Rules 2 to 4: whom to wake up after a new nano or small thread was
        /// queued on the worker target by the worker caller (the calling
        /// worker, or -1 for a thread outside of the pool).
        /// placed_by_caller tells whether the creator chose the worker (as
        /// opposed to round-robin or NUMA placement). has_spinning_worker
        /// returns whether an idle worker spins that would find the thread;
        /// it is called only if needed.
        template <typename HasSpinningWorker>
        [[nodiscard]] wake_action wake_for_small(
            scheduler_tuning_parameters const& parameters,
            std::size_t const target, std::size_t const caller,
            thread_priority const priority, threads::task_size const size,
            bool const placed_by_caller,
            HasSpinningWorker&& has_spinning_worker) const
        {
            // threads with a priority wake up workers as before
            if (priority != thread_priority::normal &&
                priority != thread_priority::default_)
            {
                return wake_action::all;
            }

            // rule 2: a thread queued for another worker wakes up only that
            // one, if it sleeps; it has nothing else to do
            // (hpx.scheduler_policy.wake_target_only). A thread larger than
            // hpx.scheduler_policy.wake_target_only_max_size wakes up one
            // other sleeping worker if the target is awake: the target may be
            // busy for a while, and the thread is worth stealing.
            if (target != caller)
            {
                if (parameters.get<std::uint32_t>(wake_target_only_) == 0)
                {
                    return wake_action::all;
                }

                HPX_ASSERT(wake_target_only_max_size_ !=
                    scheduler_tuning_parameters::npos);
                return static_cast<std::uint32_t>(size) >
                        parameters.get<std::uint32_t>(
                            wake_target_only_max_size_) ?
                    wake_action::target_or_one :
                    wake_action::target_if_sleeping;
            }

            // The calling worker runs the threads it queued for itself once
            // it is done with its current one. But it may keep running for
            // a long time without getting to them (a task that posts work
            // and goes on with its own), so one sleeping worker is woken up
            // (which then spins for a while, waking up resets its backoff):
            // - rule 3: if no idle worker spins that would find them
            //   (hpx.scheduler_policy.wake_if_nobody_spins),
            // - rule 4: if round-robin placement put them there: they may
            //   belong to a caller that waits for them without yielding
            //   (hpx.scheduler_policy.wake_one_unless_placed_by_caller).
            if ((!placed_by_caller &&
                    parameters.get<std::uint32_t>(
                        wake_one_unless_placed_by_caller_) != 0) ||
                (parameters.get<std::uint32_t>(wake_if_nobody_spins_) != 0 &&
                    !has_spinning_worker()))
            {
                return wake_action::one;
            }
            return wake_action::none;
        }

        /// Rules 6 and 7: what the given worker does for its backoff period
        /// after count periods without work. The period doubles with every
        /// one, up to hpx.max_idle_backoff_time. Periods shorter than
        /// hpx.min_idle_backoff_time are spent spinning: a timed wait lasts
        /// at least the time the OS takes to wake the thread up (a
        /// millisecond or more on Windows, the timer slack of 50 us on
        /// Linux), so a short sleep would be a long one. A spinning worker
        /// looks at its own queues every round, but at the queues it steals
        /// from only every hpx.idle_backoff_steal_check_interval
        /// microseconds, since that reads the length of the queue of every
        /// victim. The spin counts rounds instead of reading the clock:
        /// times are converted to rounds with the rate measured at startup
        /// (spin_rounds_per_us, for rounds of calibration_pauses_per_round
        /// pauses), because a round lasts from a few nanoseconds (yield on
        /// AArch64) to most of a microsecond (pause on recent Intel cores).
        [[nodiscard]] idle_step idle_step_for(
            scheduler_tuning_parameters const& parameters,
            std::size_t const worker, std::uint32_t const count,
            double const spin_rounds_per_us) const noexcept
        {
            constexpr double max_exponent =
                std::numeric_limits<double>::max_exponent - 1;
            double const exponent =
                (std::min) (static_cast<double>(count), max_exponent);

            auto const max_period = static_cast<double>(
                parameters.get<float>(worker, max_idle_backoff_time_));

            idle_step step{};
            step.period = std::chrono::microseconds(
                std::lround((std::min) (max_period, std::pow(2.0, exponent))));

            // a round of more pauses lasts longer than the measured one; the
            // rounds are also those of the sentinel, which spins through a
            // period to sleep
            step.pauses_per_round =
                parameters.get<std::uint32_t>(worker, pauses_per_round_);
            double const rounds_per_us = spin_rounds_per_us *
                calibration_pauses_per_round / step.pauses_per_round;
            auto const steal_check_interval = static_cast<double>(
                parameters.get<float>(worker, steal_check_interval_));
            step.steal_check_rounds = (std::max) (std::uint64_t(1),
                static_cast<std::uint64_t>(
                    std::llround(steal_check_interval * rounds_per_us)));

            auto const min_period = static_cast<double>(
                parameters.get<float>(worker, min_idle_backoff_time_));
            if (static_cast<double>(step.period.count()) >= min_period)
            {
                // Without a spin, sleep for the longest period at once: the
                // periods of 1 to 32 us would each end in a timed wait that
                // runs out, a wake up and a look at the queues of every
                // victim (and a timed wait lasts longer than such a period
                // anyway). A new thread still wakes the worker up.
                if (min_period <= 1.0)
                {
                    step.period = std::chrono::microseconds(
                        std::lround((std::max) (max_period, 1.0)));
                }
                return step;    // sleep, or spin as the sentinel
            }

            step.spin_rounds = (std::max) (std::uint64_t(1),
                static_cast<std::uint64_t>(std::llround(
                    static_cast<double>(step.period.count()) * rounds_per_us)));
            return step;
        }

        /// Rule 7 without a spin: whether the given worker sleeps for the
        /// maximum period at once (see idle_step_for).
        [[nodiscard]] bool sleeps_at_once(
            scheduler_tuning_parameters const& parameters,
            std::size_t const worker) const noexcept
        {
            return parameters.get<float>(worker, min_idle_backoff_time_) <=
                1.0f;
        }

        /// The backoff step (0 for the first) in which an idle period of
        /// the given length would have ended with the periods of rule 6
        /// (1, 2, 4 ... us, at most longest each): a worker that sleeps
        /// at once is counted in that step, so that the counts mean the
        /// same with and without a spin.
        [[nodiscard]] static std::uint32_t step_of_idle_time(
            double const idle_us, double const longest) noexcept
        {
            std::uint32_t step = 0;
            double period = 1.0;
            double end = 1.0;
            while (end < idle_us && step < scheduler_tuning_counters::steps - 1)
            {
                ++step;
                period = (std::min) (2.0 * period, longest);
                end += period;
            }
            return step;
        }

        /// The time in microseconds the backoff steps before the given one
        /// take with the periods of rule 6: an idle period that ends right
        /// after it is counted in that step by step_of_idle_time.
        [[nodiscard]] static double idle_time_before_step(
            std::uint32_t const step, double const longest) noexcept
        {
            // all later steps are counted with the last one
            std::uint32_t const steps = (std::min) (step,
                static_cast<std::uint32_t>(
                    scheduler_tuning_counters::steps - 1));
            double period = 1.0;
            double idle_us = 0.0;
            for (std::uint32_t i = 0; i != steps; ++i)
            {
                idle_us += period;
                period = (std::min) (2.0 * period, longest);
            }
            return idle_us;
        }

        /// Rule 7 in fast idle mode: the scale of the empty rounds of the
        /// scheduling loop before each backoff step, which last about as
        /// long as the step times this (see
        /// scheduler_base::idle_round_limit).
        [[nodiscard]] float idle_rounds_scale(
            scheduler_tuning_parameters const& parameters,
            std::size_t const worker) const noexcept
        {
            return parameters.get<float>(worker, rounds_scale_);
        }

        /// The maximum period of the given worker in microseconds.
        [[nodiscard]] double max_idle_period(
            scheduler_tuning_parameters const& parameters,
            std::size_t const worker) const noexcept
        {
            return static_cast<double>(
                parameters.get<float>(worker, max_idle_backoff_time_));
        }

        /// Rule 7 in fast idle mode: the cap of the empty rounds of the
        /// scheduling loop before each backoff step in microseconds, 0 for
        /// none (see scheduler_base::idle_round_limit).
        [[nodiscard]] double fast_idle_cap_time(
            scheduler_tuning_parameters const& parameters) const noexcept
        {
            return static_cast<double>(parameters.get<float>(cap_time_));
        }

        /// Rule 8: a worker woken up by a notification may steal once
        /// without the early minima of the scheduler
        /// (hpx.scheduler_policy.free_pass_after_wake).
        [[nodiscard]] bool free_pass_after_wake(
            scheduler_tuning_parameters const& parameters) const noexcept
        {
            return parameters.get<std::uint32_t>(free_pass_after_wake_) != 0;
        }

        /// Rule 9: an idle worker that would sleep spins through the period
        /// as the sentinel if no other worker of the pool does
        /// (hpx.scheduler_policy.idle_sentinel).
        [[nodiscard]] bool idle_sentinel(
            scheduler_tuning_parameters const& parameters) const noexcept
        {
            return parameters.get<std::uint32_t>(idle_sentinel_) != 0;
        }

    private:
        std::size_t wake_one_max_size_ = scheduler_tuning_parameters::npos;
        std::size_t wake_target_only_ = scheduler_tuning_parameters::npos;
        std::size_t wake_target_only_max_size_ =
            scheduler_tuning_parameters::npos;
        std::size_t wake_if_nobody_spins_ = scheduler_tuning_parameters::npos;
        std::size_t wake_one_unless_placed_by_caller_ =
            scheduler_tuning_parameters::npos;
        std::size_t max_idle_backoff_time_ = scheduler_tuning_parameters::npos;
        std::size_t min_idle_backoff_time_ = scheduler_tuning_parameters::npos;
        std::size_t steal_check_interval_ = scheduler_tuning_parameters::npos;
        std::size_t pauses_per_round_ = scheduler_tuning_parameters::npos;
        std::size_t rounds_scale_ = scheduler_tuning_parameters::npos;
        std::size_t cap_time_ = scheduler_tuning_parameters::npos;
        std::size_t free_pass_after_wake_ = scheduler_tuning_parameters::npos;
        std::size_t idle_sentinel_ = scheduler_tuning_parameters::npos;
    };

    /// The rules of scheduling_policy together with their tunable settings
    /// and the tuner that decides their values, used by the
    /// local-priority-tuned-fifo scheduler. wake_for_small has the interface of
    /// fixed_scheduling_rules::wake_for_small.
    HPX_CXX_CORE_EXPORT class tuned_scheduling_rules
    {
    public:
        explicit tuned_scheduling_rules(std::size_t const num_workers)
          : parameters_(num_workers)
          , counters_(num_workers)
        {
        }

        // rules 6 to 9 come from the tunable settings (see
        // scheduler_base::idle_callback_with_rules)
        static constexpr bool tunes_idle = true;

        // The scheduler reports events to these rules where they happen
        // (the on_... functions below), with what it knows about them; the
        // rules decide what to count for the tuner (see
        // scheduler_tuning_counters). The counters are kept here, next to the
        // settings the tuner changes in response.
        static constexpr bool counts = true;

        // The events, of the given worker (or of a thread that is not a
        // worker of the pool, see scheduler_tuning_counters::external).
        // Counting doesn't change a decision of the rules, so it is allowed
        // where the scheduler only reads them (idle_callback).
        //
        // Why: a tuner sees the scheduler only through these counts (see
        // scheduler_tuning_counters); it reads them every update period and
        // works with the differences to its last reading. The adaptive-spin
        // tuner reads the four step counters of how idle periods end
        // (on_spin_end, on_sentinel, on_woken_up, on_rounds_found_work);
        // the others are for the recording tuner, the performance counters
        // of the tuned scheduler, and rules that come to depend on the task
        // size.
        //
        // When: each is called by the scheduler right where the event
        // happens, on the thread that makes it happen. The scheduler calls
        // them only if Rules::counts (the fixed rules of the default
        // schedulers have none, so the calls compile away there). Many are
        // on hot paths (every thread created, run or stolen), so each is a
        // relaxed increment of a counter only the worker itself writes,
        // with no fence and no clock read; only events of threads outside
        // the pool use an atomic add on the shared counters. None is called
        // inside a spin round: the spin's outcome is counted after it ends.

        /// A thread of the given size was created. Called by
        /// local_priority_queue_scheduler::create_thread (and so for
        /// create_work too) for every new thread, after it was queued, by
        /// the creating thread: worker is the creator (external for a
        /// thread outside the pool), not the worker the thread was queued
        /// for. With on_run it shows how much of the work is sized, which
        /// decides how much the wake rules for sized threads matter.
        void on_created(std::size_t const worker,
            threads::task_size const size) const noexcept
        {
            counters_.add(worker, created_of(size));
        }

        /// A thread of the given size was handed to the worker to run.
        /// Called by local_priority_queue_scheduler::get_next_thread on the
        /// worker itself, each time it gets a thread from its own queues or
        /// by stealing (stolen threads are also counted by on_stolen): what
        /// the workers run, by size, as opposed to what was created.
        void on_run(std::size_t const worker,
            threads::task_size const size) const noexcept
        {
            counters_.add(worker, run_of(size));
        }

        /// The worker stole a thread of the given size from the pending
        /// queues of another one. Called on the stealing worker from its
        /// look for work (local_priority_queue_scheduler::
        /// attempt_stealing_pending), once per stolen thread, high priority
        /// queues included: how much of the work moves between workers.
        void on_stolen(std::size_t const worker,
            threads::task_size const size) const noexcept
        {
            counters_.add(worker, stolen_of(size));
        }

        /// The worker stole from the staged queues of another one, which
        /// got it threads (counted once per victim, not per thread).
        /// Called on the stealing worker from
        /// local_priority_queue_scheduler::attempt_stealing when converting
        /// a victim's staged threads (task descriptions not yet turned into
        /// threads) put threads into its own queues. Staged threads have no
        /// size yet, so they are counted apart from on_stolen.
        void on_staged_steal(std::size_t const worker) const noexcept
        {
            counters_.add(worker, scheduler_counter::steal_staged);
        }

        /// What the rules decided to wake up for a new thread up to
        /// hpx.scheduler_policy.wake_one_max_size (see wake_for_small).
        /// Called by the creating thread
        /// (local_priority_queue_scheduler::wake_up_for_small), right after
        /// the decision and before it is carried out: how often each wake
        /// rule fires, whether or not anybody was asleep.
        void on_wake_decision(
            std::size_t const worker, wake_action const action) const noexcept
        {
            switch (action)
            {
            case wake_action::none:
                counters_.add(worker, scheduler_counter::wake_none);
                break;
            case wake_action::target_if_sleeping:
                [[fallthrough]];
            case wake_action::target_or_one:
                // both are rule 2's decision
                counters_.add(
                    worker, scheduler_counter::wake_target_if_sleeping);
                break;
            case wake_action::one:
                counters_.add(worker, scheduler_counter::wake_one);
                break;
            default:
                counters_.add(worker, scheduler_counter::wake_all);
                break;
            }
        }

        /// A new thread above that size or without a size, for which its
        /// creator wakes up sleeping workers as before. Called by the
        /// creating thread in local_priority_queue_scheduler::create_thread
        /// instead of on_wake_decision (the wake up itself follows in
        /// do_some_work): together the two say which share of the new
        /// threads the wake rules decide for.
        void on_wake_by_creator(std::size_t const worker) const noexcept
        {
            counters_.add(worker, scheduler_counter::wake_by_creator);
        }

        /// A wake up for a new thread found a worker asleep. Called by the
        /// creating thread after wake_action::one woke up a sleeping worker
        /// (local_priority_queue_scheduler::wake_up_for_small); not called
        /// if all workers were awake. A wake up costs the woken worker
        /// microseconds (a millisecond or more on Windows), so this counts
        /// what the wake rules cost.
        void on_woke_sleeper(std::size_t const worker) const noexcept
        {
            counters_.add(worker, scheduler_counter::woke_sleeper);
        }

        /// A new thread woke up the sleeping worker it was queued for, while
        /// another worker spun or the sentinel did (as far as the scheduler
        /// could tell right after the wake up). Called by the creating
        /// thread after wake_action::target_if_sleeping found its target
        /// asleep (local_priority_queue_scheduler::wake_up_for_small). The
        /// two flags are read only after a wake up, which costs far more
        /// than reading them: they count the wake ups a placement that
        /// prefers awake workers would have saved.
        void on_woke_target_sleeper(std::size_t const worker,
            bool const other_spinning,
            bool const sentinel_spinning) const noexcept
        {
            counters_.add(worker, scheduler_counter::woke_sleeper);
            if (other_spinning)
            {
                counters_.add(
                    worker, scheduler_counter::sleeper_woken_while_spinning);
            }
            if (sentinel_spinning)
            {
                counters_.add(
                    worker, scheduler_counter::sleeper_woken_with_sentinel);
            }
        }

        // The events of an idle worker's backoff, in the given step (0 for
        // the first; see scheduler_step_counter).
        //
        // These are called by the idle worker itself from
        // scheduler_base::idle_callback_with_rules, which the scheduling
        // loop calls once a worker found no work for a while; each call of
        // it is one backoff step, and step is the number of steps taken
        // since the worker last found work. They are what adaptive-spin
        // learns from: in which step an idle period ended, and whether the
        // worker was awake (spin, sentinel, rounds) or asleep (woken up)
        // then. Only the step counters that end an idle period with work
        // go into its model; the rest (spins that ran out, timed waits
        // that ran out, work seen before sleeping) shows how the steps are
        // spent.

        /// The worker's spin through the step ended, as given. A spin that
        /// found work is also counted by its step. Called right after the
        /// spin (outside of it, so that counting costs no round), for every
        /// step shorter than hpx.min_idle_backoff_time. A spin that found
        /// work is an idle period that ended awake in this step: what the
        /// spin saved; one that ran out is the price of the spin.
        void on_spin_end(std::size_t const worker, std::uint32_t const step,
            idle_spin_end const how) const noexcept
        {
            switch (how)
            {
            case idle_spin_end::own_work:
                counters_.add(worker, scheduler_counter::idle_spin_own_work);
                counters_.add_step(
                    worker, scheduler_step_counter::spin_found_work, step);
                break;
            case idle_spin_end::work_to_steal:
                counters_.add(
                    worker, scheduler_counter::idle_spin_work_to_steal);
                counters_.add_step(
                    worker, scheduler_step_counter::spin_found_work, step);
                break;
            default:
                counters_.add(worker, scheduler_counter::idle_spin_ran_out);
                break;
            }
        }

        /// The worker spun through the step as the sentinel instead of
        /// sleeping, counted by its step (sentinel_spun); if it found work,
        /// that is also counted by its step (sentinel_found_work).
        /// Called after the sentinel's spin, for a step the worker would
        /// have slept through, when no other worker was the sentinel. For
        /// the tuner it stands for a sleeping worker that was woken up
        /// (without the sentinel a notification would have ended the
        /// sleep), so it counts with woken_up. For a worker without a spin
        /// the step is the one its time spun would have ended in on the
        /// ladder (step_of_idle_time; the clock is read before and after
        /// the sentinel's spin, which lasts the longest period).
        ///
        /// A sentinel with background work doesn't spin, it goes on with its
        /// scheduling loop until it finds work. Each backoff period it stays
        /// awake through is counted as it completes, and the period in which
        /// it finds work is counted here, in the step its idle time ends in
        /// on the ladder.
        void on_sentinel(std::size_t const worker, std::uint32_t const step,
            bool const found_work) const noexcept
        {
            counters_.add(worker, scheduler_counter::idle_sentinel);
            counters_.add_step(
                worker, scheduler_step_counter::sentinel_spun, step);
            if (found_work)
            {
                counters_.add_step(
                    worker, scheduler_step_counter::sentinel_found_work, step);
            }
        }

        /// In fast idle mode the worker found work in the empty rounds of its
        /// scheduling loop after count backoff steps, before the next one;
        /// counted by that step (by the step its idle time ends in, for a
        /// worker that sleeps at once, see step_of_idle_time). Called by the
        /// worker from the scheduler's on_found_work, which the scheduling
        /// loop calls whenever it got a thread, before it resets the
        /// backoff; the scheduler passes it on only in fast idle mode and
        /// only after at least one empty round. Normal mode isn't counted:
        /// its rounds aren't tied to the steps (hpx.max_idle_loop_count of
        /// them before each), so where in them a period ended says nothing
        /// about the step. These periods ended awake, before the step: what
        /// the rounds saved, and what decides the rounds scale.
        void on_rounds_found_work(
            std::size_t const worker, std::uint32_t const count) const noexcept
        {
            // A worker that sleeps at once took count sleeps of the longest
            // period, not count steps of the ladder: it is counted in the
            // step that much idle time ends in on the ladder (count * M
            // us, M = 1000: two sleeps are 2000 us, the last step), so the
            // counts mean the same with and without a spin.
            std::uint32_t step = count;
            if (count != 0 && policy_.sleeps_at_once(parameters_, worker))
            {
                step = scheduling_policy::step_of_idle_time(
                    static_cast<double>(count) *
                        policy_.max_idle_period(parameters_, worker),
                    policy_.max_idle_period(parameters_, worker));
            }
            counters_.add_step(
                worker, scheduler_step_counter::rounds_found_work, step);
        }

        /// The worker saw work before it went to sleep for the step. Called
        /// after the worker announced itself as sleeping and looked at the
        /// queues once more, when that look found work: the sleep is
        /// skipped, so there is no wake up to count. It shows how often the
        /// last look before a sleep pays; the step isn't counted, the
        /// period goes on in the scheduling loop.
        void on_work_before_sleep(
            std::size_t const worker, std::uint32_t /* step */) const noexcept
        {
            counters_.add(worker, scheduler_counter::idle_work_before_wait);
        }

        /// The worker goes to sleep for the step. Called right before the
        /// timed wait, after the last look found no work: with on_woken_up
        /// it shows how many sleeps end by a notification and how many run
        /// out, step by step.
        void on_going_to_sleep(
            std::size_t const worker, std::uint32_t const step) const noexcept
        {
            counters_.add_step(
                worker, scheduler_step_counter::going_to_sleep, step);
        }

        /// The worker's sleep for the step ended, by a notification or when
        /// the step ran out. A notification is also counted by its step.
        /// Called right after the timed wait returned. A notification means
        /// a new thread arrived while the worker slept: an idle period that
        /// ended asleep in this step, which cost a wake up. A sleep that ran
        /// out isn't the end of a period (the worker goes on with the next
        /// step) and is counted only in total. For a worker without a spin
        /// the step is the one its time asleep ends in on the ladder
        /// (step_of_idle_time; one clock read before and one after the
        /// sleep, which costs far less than the sleep).
        void on_woken_up(std::size_t const worker, std::uint32_t const step,
            bool const notified) const noexcept
        {
            if (notified)
            {
                counters_.add(worker, scheduler_counter::idle_wait_notified);
                counters_.add_step(
                    worker, scheduler_step_counter::woken_up, step);
            }
            else
            {
                counters_.add(worker, scheduler_counter::idle_wait_timed_out);
            }
        }

        [[nodiscard]] scheduler_tuning_counters const& counters() const noexcept
        {
            return counters_;
        }

        /// Register the settings of all rules, with the values of the given
        /// configuration.
        void register_parameters(thread_queue_init_parameters const& init,
            scheduling_policy_init_parameters const& policy_init)
        {
            policy_.register_idle_parameters(parameters_, init, policy_init);
            policy_.register_wake_parameters(parameters_, policy_init);
        }

        /// Let the tuner see the scheduler's polling role (see
        /// scheduler_tuning_counters::watch_polling_role). Called before
        /// set_tuner.
        void watch_polling_role(std::atomic<std::uint32_t> const& holders,
            std::uint32_t (*polls)(void const*) noexcept = nullptr,
            void const* context = nullptr) noexcept
        {
            counters_.watch_polling_role(holders, polls, context);
        }

        /// Set once the scheduler is constructed, before its workers start:
        /// the tuner that decides the values of the settings (see
        /// hpx.scheduler_tuner).
        void set_tuner(std::unique_ptr<scheduler_tuner> tuner)
        {
            HPX_ASSERT(tuner);
            tuner_ = HPX_MOVE(tuner);
            tuner_->attach(parameters_);
        }

        /// How often the tuner wants to see the counters (see
        /// scheduler_tuner::update_period), zero if never.
        [[nodiscard]] std::chrono::milliseconds update_period() const
        {
            HPX_ASSERT(tuner_);
            return tuner_->update_period();
        }

        /// Let the tuner see the counters and change the settings, called
        /// every update_period by a worker of the scheduler's pool.
        void update_tuner()
        {
            HPX_ASSERT(tuner_);
            tuner_->update(counters_, parameters_);
        }

        /// The tuner (see set_tuner), for tools that look at what it was
        /// given.
        [[nodiscard]] scheduler_tuner const* tuner() const noexcept
        {
            return tuner_.get();
        }

        [[nodiscard]] scheduler_tuning_parameters& parameters() noexcept
        {
            return parameters_;
        }
        [[nodiscard]] scheduler_tuning_parameters const& parameters()
            const noexcept
        {
            return parameters_;
        }

        [[nodiscard]] scheduling_policy const& policy() const noexcept
        {
            return policy_;
        }

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        // rules 6 and 7 from the tunable settings
        [[nodiscard]] idle_step idle_step_for(std::size_t const worker,
            std::uint32_t const count,
            double const spin_rounds_per_us) const noexcept
        {
            return policy_.idle_step_for(
                parameters_, worker, count, spin_rounds_per_us);
        }

        // rule 7 without a spin: the worker sleeps for the maximum period
        // at once; its counts are kept by the step an idle period of the
        // given length would have ended in otherwise
        [[nodiscard]] bool sleeps_at_once(
            std::size_t const worker) const noexcept
        {
            return policy_.sleeps_at_once(parameters_, worker);
        }

        [[nodiscard]] std::uint32_t step_of_idle_time(
            std::size_t const worker, double const idle_us) const noexcept
        {
            return scheduling_policy::step_of_idle_time(
                idle_us, policy_.max_idle_period(parameters_, worker));
        }

        [[nodiscard]] double idle_time_before_step(
            std::size_t const worker, std::uint32_t const step) const noexcept
        {
            return scheduling_policy::idle_time_before_step(
                step, policy_.max_idle_period(parameters_, worker));
        }

        // rule 7 in fast idle mode: the scale of the rounds before a step,
        // and the maximum period the steps are capped at (us)
        [[nodiscard]] float idle_rounds_scale(
            std::size_t const worker) const noexcept
        {
            return policy_.idle_rounds_scale(parameters_, worker);
        }

        [[nodiscard]] double max_idle_period(
            std::size_t const worker) const noexcept
        {
            return policy_.max_idle_period(parameters_, worker);
        }

        [[nodiscard]] double fast_idle_cap_time() const noexcept
        {
            return policy_.fast_idle_cap_time(parameters_);
        }

        // rule 8 from the tunable settings
        [[nodiscard]] bool free_pass_after_wake() const noexcept
        {
            return policy_.free_pass_after_wake(parameters_);
        }

        // rule 9 from the tunable settings
        [[nodiscard]] bool idle_sentinel() const noexcept
        {
            return policy_.idle_sentinel(parameters_);
        }
#endif

        template <typename HasSpinningWorker>
        [[nodiscard]] wake_action wake_for_small(
            thread_queue_init_parameters const&, std::size_t const target,
            std::size_t const caller, thread_priority const priority,
            threads::task_size const size, bool const placed_by_caller,
            HasSpinningWorker&& has_spinning_worker) const
        {
            return policy_.wake_for_small(parameters_, target, caller, priority,
                size, placed_by_caller,
                HPX_FORWARD(HasSpinningWorker, has_spinning_worker));
        }

    private:
        scheduler_tuning_parameters parameters_;
        mutable scheduler_tuning_counters counters_;
        scheduling_policy policy_;
        std::unique_ptr<scheduler_tuner> tuner_;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
