//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/thread_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <atomic>
#include <numeric>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

// What a tuner can see of a running scheduler. A tuner decides the values of
// the tunable settings of a scheduler (see scheduler_tuning_parameters); to
// do that from what the scheduler does instead of from fixed values, it reads
// these counters from time to time (see scheduler_tuner::update) and compares
// them with its earlier reading. The scheduler counts where it makes its
// decisions:
//
// - which threads it gets, runs and steals, and of which size (task_size):
//   the share of sized threads decides how much the rules that depend on the
//   size matter, today those for waking up workers, later others;
// - whom it wakes up for a new thread: by the rules for threads up to
//   hpx.scheduler_policy.wake_one_max_size (nano and small by default, see
//   wake_action), or as before by the creator of the thread; and how often
//   that wakes up a sleeping worker, in particular while another worker is
//   awake and could have run the thread (what a placement that prefers awake
//   workers would save);
// - how its workers' idle periods end (spinning or sleeping, finding work or
//   not), and in which step of the backoff (see scheduler_step_counter):
//   what the backoff and spin settings decide;
// - how often its workers steal.
//
// A rule that comes to depend on the size adds counters of its own; the
// names of all counters are checked against this list
// (get_scheduler_counter_name).
//
// Only a scheduler with a tuner counts (tuned_scheduling_rules), the default
// scheduler does not. Nothing is counted inside a spin round, and no clock is
// read.

namespace hpx::threads::policies {

    /// The events a scheduler with tunable settings counts for its tuner (see
    /// scheduler_tuning_counters).
    HPX_CXX_CORE_EXPORT enum class scheduler_counter : std::uint8_t {
        /// threads created, by task size (unknown, nano, small, medium,
        /// large; see created_of)
        created_unknown,
        created_nano,
        created_small,
        created_medium,
        created_large,

        /// threads handed to a worker to run, by task size (see run_of)
        run_unknown,
        run_nano,
        run_small,
        run_medium,
        run_large,

        /// the decisions for new threads up to
        /// hpx.scheduler_policy.wake_one_max_size (see wake_action)
        wake_none,
        wake_target_if_sleeping,
        wake_one,
        wake_all,

        /// new threads the scheduler leaves to their creator (unsized ones
        /// and those above hpx.scheduler_policy.wake_one_max_size):
        /// create_thread and create_work call do_some_work for them, which
        /// wakes up sleeping workers as before; counted as decisions, not as
        /// wake ups
        wake_by_creator,

        /// a wake up by the rules (wake_target_if_sleeping, wake_one) that
        /// found a worker asleep
        woke_sleeper,

        /// a new thread woke up the sleeping worker it was queued for while
        /// another worker was spinning, or while the sentinel spun
        sleeper_woken_while_spinning,
        sleeper_woken_with_sentinel,

        /// how a worker's idle periods ended: while spinning it saw work in
        /// its own queues, or work to steal, or the spin ran out; it spun as
        /// the sentinel; before waiting it saw work; its wait was ended by a
        /// notification, or ran out
        idle_spin_own_work,
        idle_spin_work_to_steal,
        idle_spin_ran_out,
        idle_sentinel,
        idle_work_before_wait,
        idle_wait_notified,
        idle_wait_timed_out,

        /// threads stolen from the pending queues, by task size (see
        /// stolen_of)
        stolen_unknown,
        stolen_nano,
        stolen_small,
        stolen_medium,
        stolen_large,

        /// steals from the staged queues that got threads (converted before
        /// the threads exist, so not by size)
        steal_staged,

        count
    };

    namespace detail {

        // The counter for the given size in the group of five counters that
        // starts with unknown (unknown, nano, small, medium, large). The
        // size comes from the 3 bits of a schedule hint, which can hold more
        // values than there are sizes; an invalid one is counted as unknown,
        // so that it can't count another event or write past the counters.
        HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr scheduler_counter
        counter_of_size(scheduler_counter const unknown,
            threads::task_size const size) noexcept
        {
            HPX_ASSERT(size <= threads::task_size::large);
            std::uint8_t const offset = size <= threads::task_size::large ?
                static_cast<std::uint8_t>(size) :
                static_cast<std::uint8_t>(threads::task_size::unknown);
            return static_cast<scheduler_counter>(
                static_cast<std::uint8_t>(unknown) + offset);
        }
    }    // namespace detail

    /// The counter of threads created of the given size.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr scheduler_counter created_of(
        threads::task_size const size) noexcept
    {
        return detail::counter_of_size(
            scheduler_counter::created_unknown, size);
    }

    /// The counter of threads run of the given size.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr scheduler_counter run_of(
        threads::task_size const size) noexcept
    {
        return detail::counter_of_size(scheduler_counter::run_unknown, size);
    }

    /// The counter of threads stolen of the given size.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr scheduler_counter stolen_of(
        threads::task_size const size) noexcept
    {
        return detail::counter_of_size(scheduler_counter::stolen_unknown, size);
    }

    // each group of counters by size has one counter for every size
    static_assert(static_cast<std::uint8_t>(scheduler_counter::created_large) -
            static_cast<std::uint8_t>(scheduler_counter::created_unknown) ==
        static_cast<std::uint8_t>(threads::task_size::large));
    static_assert(static_cast<std::uint8_t>(scheduler_counter::run_large) -
            static_cast<std::uint8_t>(scheduler_counter::run_unknown) ==
        static_cast<std::uint8_t>(threads::task_size::large));
    static_assert(static_cast<std::uint8_t>(scheduler_counter::stolen_large) -
            static_cast<std::uint8_t>(scheduler_counter::stolen_unknown) ==
        static_cast<std::uint8_t>(threads::task_size::large));

    /// The name of the given counter, as used in the records of a tuner.
    HPX_CXX_CORE_EXPORT [[nodiscard]] HPX_CORE_EXPORT char const*
    get_scheduler_counter_name(scheduler_counter c) noexcept;

    /// The idle events a scheduler with tunable settings counts by the step
    /// of the idle backoff they happen in (see
    /// scheduler_tuning_counters::get_step). The steps last 1, 2, 4, ...
    /// microseconds (up to hpx.max_idle_backoff_time); a worker spins
    /// through the steps shorter than hpx.min_idle_backoff_time and sleeps
    /// through the others. The steps are counted, not timed.
    HPX_CXX_CORE_EXPORT enum class scheduler_step_counter : std::uint8_t {
        /// a spin in this step found work, in the worker's own queues or to
        /// steal
        spin_found_work,

        /// a worker went to sleep for this step
        going_to_sleep,

        /// a notification woke up a worker that slept for this step
        woken_up,

        /// a worker that spun through this step as the sentinel, instead of
        /// sleeping, found work
        sentinel_found_work,

        /// a worker found work in the empty rounds of its scheduling loop
        /// before this step (after the steps before it ran out)
        rounds_found_work,

        count
    };

    /// The name of the given step counter, as used in the records of a
    /// tuner.
    HPX_CXX_CORE_EXPORT [[nodiscard]] HPX_CORE_EXPORT char const*
    get_scheduler_step_counter_name(scheduler_step_counter c) noexcept;

    /// How an idle worker's spin ended: it saw work in its own queues, or
    /// work to steal, or the spin ran out.
    HPX_CXX_CORE_EXPORT enum class idle_spin_end : std::uint8_t {
        own_work,
        work_to_steal,
        ran_out
    };

    namespace detail {

        /// The word of the polling role of polling_workers::load (see
        /// scheduler_base::set_polling_workers): the holders in its low 16
        /// bits, the takes (the generation, modulo 2^32) in the next 32
        /// bits, and the vacancies (modulo 2^16) in its high 16 bits: the
        /// takes that found no holder, each of which ended a time in which
        /// no worker polled. The carry of the takes adds one vacancy every
        /// 2^32 takes, too few to matter to a tuner.
        HPX_CXX_CORE_EXPORT struct polling_role_word
        {
            /// The most holders the word counts.
            static constexpr std::uint32_t max_holders = 0xffffu;

            static constexpr std::uint64_t one_holder = 1;
            static constexpr std::uint64_t one_take =
                static_cast<std::uint64_t>(1) << 16;
            static constexpr std::uint64_t one_vacancy =
                static_cast<std::uint64_t>(1) << 48;

            [[nodiscard]] static constexpr std::uint32_t holders(
                std::uint64_t const word) noexcept
            {
                return static_cast<std::uint32_t>(word & max_holders);
            }

            [[nodiscard]] static constexpr std::uint32_t takes(
                std::uint64_t const word) noexcept
            {
                return static_cast<std::uint32_t>(word >> 16);
            }

            [[nodiscard]] static constexpr std::uint16_t vacancies(
                std::uint64_t const word) noexcept
            {
                return static_cast<std::uint16_t>(word >> 48);
            }
        };
    }    // namespace detail

    /// Counters of the events of a scheduler, kept per worker. A worker's
    /// counters are written only by that worker, with relaxed loads and
    /// stores on lines of their own, so counting costs no atomic
    /// read-modify-write and no line shared with other workers. Events of
    /// threads that are not workers of the scheduler's pool (a thread created
    /// from outside the pool) go to one more set of counters, which is shared
    /// and updated atomically. A tuner reads the counters while they are
    /// written, so what it reads is approximate.
    ///
    /// The counters are 32 bits wide and wrap around: a tuner compares two
    /// readings (the later minus the earlier one, as a std::uint32_t), which
    /// is right as long as fewer than 2^32 events of a kind happen between
    /// them. A tuner that wants the totals since the start adds up these
    /// differences itself (see record_tuner).
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT scheduler_tuning_counters
    {
    public:
        /// The number of counters.
        static constexpr std::size_t size =
            static_cast<std::size_t>(scheduler_counter::count);

        /// The index of the shared counters for threads that are not workers
        /// of the pool.
        static constexpr std::size_t external = static_cast<std::size_t>(-1);

        explicit scheduler_tuning_counters(std::size_t num_workers);

        // owned by the scheduler's rules, which hand out references to them
        scheduler_tuning_counters(scheduler_tuning_counters const&) = delete;
        scheduler_tuning_counters(scheduler_tuning_counters&&) = delete;
        scheduler_tuning_counters& operator=(
            scheduler_tuning_counters const&) = delete;
        scheduler_tuning_counters& operator=(
            scheduler_tuning_counters&&) = delete;

        /// The number of workers the counters are kept for.
        [[nodiscard]] std::size_t num_workers() const noexcept
        {
            return values_.size();
        }

        /// Count an event of the given worker, or of a thread that is not a
        /// worker (any worker number out of range, see external).
        void add(std::size_t const worker, scheduler_counter const c,
            std::uint32_t const n = 1) noexcept
        {
            auto const i = static_cast<std::size_t>(c);
            HPX_ASSERT(i < size);
            if (worker < values_.size())
            {
                // only this worker writes its counters
                auto& value = values_[worker].data_.values[i];
                value.store(value.load(std::memory_order_relaxed) + n,
                    std::memory_order_relaxed);
            }
            else
            {
                external_.data_[i].fetch_add(n, std::memory_order_relaxed);
            }
        }

        /// The number of steps of the idle backoff the step counters are kept
        /// for (see scheduler_step_counter): steps 0 to steps - 2 have a
        /// counter each, the later ones share the last (about a millisecond
        /// and longer).
        static constexpr std::size_t steps = 11;

        /// The number of step counters.
        static constexpr std::size_t step_counters =
            static_cast<std::size_t>(scheduler_step_counter::count);

        /// Count an event of the given worker in the given step of its idle
        /// backoff (0 for the first; later steps than the last counter are
        /// counted with it). Only the worker itself counts its steps;
        /// threads that are not workers don't back off.
        void add_step(std::size_t const worker, scheduler_step_counter const c,
            std::uint32_t const step) noexcept
        {
            auto const i = static_cast<std::size_t>(c);
            HPX_ASSERT(i < step_counters);
            if (worker < values_.size())
            {
                // only this worker writes its counters
                auto& value = values_[worker].data_.by_step[i][(
                    std::min) (static_cast<std::size_t>(step), steps - 1)];
                value.store(value.load(std::memory_order_relaxed) + 1,
                    std::memory_order_relaxed);
            }
        }

        /// The value of the given step counter of the given worker for the
        /// given step (see add_step); 0 for the shared counters (external).
        /// It wraps around as the other counters do.
        [[nodiscard]] std::uint32_t get_step(std::size_t const worker,
            scheduler_step_counter const c,
            std::size_t const step) const noexcept
        {
            auto const i = static_cast<std::size_t>(c);
            HPX_ASSERT(i < step_counters);
            return worker < values_.size() ?
                values_[worker]
                    .data_.by_step[i][(std::min) (step, steps - 1)]
                    .load(std::memory_order_relaxed) :
                0;
        }

        /// The sum of the given step counter over all workers and steps; it
        /// wraps around as the counters do.
        [[nodiscard]] std::uint32_t get_step_total(
            scheduler_step_counter const c) const noexcept
        {
            auto const i = static_cast<std::size_t>(c);
            HPX_ASSERT(i < step_counters);
            return std::accumulate(values_.begin(), values_.end(),
                std::uint32_t(0), [i](std::uint32_t const sum, auto const& w) {
                    auto const& by_step = w.data_.by_step[i];
                    return std::accumulate(by_step.begin(), by_step.end(), sum,
                        [](std::uint32_t const total,
                            std::atomic<std::uint32_t> const& value) {
                            return static_cast<std::uint32_t>(
                                total + value.load(std::memory_order_relaxed));
                        });
                });
        }

        /// Let a tuner see the polling role: its word (see
        /// detail::polling_role_word) and how often its holders polled the
        /// network (polls(context), modulo 2^32, if given). The scheduler
        /// owns both, and they have to outlive the counters. Called by a
        /// scheduler with a polling role before its tuner is attached.
        void watch_polling_role(std::atomic<std::uint64_t> const& word,
            std::uint32_t (*polls)(void const*) noexcept = nullptr,
            void const* context = nullptr) noexcept
        {
            polling_role_ = &word;
            polling_role_polls_ = polls;
            polling_role_context_ = context;
        }

        /// Whether the scheduler lets a tuner see its polling role.
        [[nodiscard]] bool has_polling_role() const noexcept
        {
            return polling_role_ != nullptr;
        }

        /// The workers that hold the polling role now, 0 without a role.
        [[nodiscard]] std::uint32_t polling_role_holders() const noexcept
        {
            return polling_role_ == nullptr ?
                0 :
                detail::polling_role_word::holders(
                    polling_role_->load(std::memory_order_relaxed));
        }

        /// How often a worker took the polling role, modulo 2^32 (the
        /// difference of two readings is the takes between them), 0 without
        /// a role.
        [[nodiscard]] std::uint32_t polling_role_takes() const noexcept
        {
            return polling_role_ == nullptr ?
                0 :
                detail::polling_role_word::takes(
                    polling_role_->load(std::memory_order_relaxed));
        }

        /// How often a worker took the polling role when no worker held it,
        /// modulo 2^16 (the difference of two readings, as a std::uint16_t,
        /// is the vacancies between them), 0 without a role.
        [[nodiscard]] std::uint16_t polling_role_vacancies() const noexcept
        {
            return polling_role_ == nullptr ?
                0 :
                detail::polling_role_word::vacancies(
                    polling_role_->load(std::memory_order_relaxed));
        }

        /// How often the holders of the polling role polled the network,
        /// modulo 2^32 (the difference of two readings is the polls between
        /// them), 0 if the scheduler doesn't count them.
        [[nodiscard]] std::uint32_t polling_role_polls() const noexcept
        {
            return polling_role_polls_ == nullptr ?
                0 :
                polling_role_polls_(polling_role_context_);
        }

        /// The value of the given counter of the given worker, or of the
        /// shared counters (external); it wraps around (see above).
        [[nodiscard]] std::uint32_t get(
            std::size_t const worker, scheduler_counter const c) const noexcept
        {
            auto const i = static_cast<std::size_t>(c);
            HPX_ASSERT(i < size);
            return worker < values_.size() ?
                values_[worker].data_.values[i].load(
                    std::memory_order_relaxed) :
                external_.data_[i].load(std::memory_order_relaxed);
        }

    private:
        using counter_values = std::array<std::atomic<std::uint32_t>, size>;
        using step_values =
            std::array<std::array<std::atomic<std::uint32_t>, steps>,
                step_counters>;

        // the counters of a worker, and its counters by backoff step
        struct worker_counters
        {
            counter_values values;
            step_values by_step;
        };
        std::vector<util::aligned_line_data<worker_counters>> values_;
        util::aligned_line_data<counter_values> external_;

        // the word of the scheduler's polling role, if it has one, and the
        // polls of its holders
        std::atomic<std::uint64_t> const* polling_role_ = nullptr;
        std::uint32_t (*polling_role_polls_)(void const*) noexcept = nullptr;
        void const* polling_role_context_ = nullptr;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
