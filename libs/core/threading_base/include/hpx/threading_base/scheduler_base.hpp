//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/allocator_support.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/threading_base/scheduler_mode.hpp>
#include <hpx/threading_base/scheduler_state.hpp>
#include <hpx/threading_base/scheduling_policy.hpp>
#include <hpx/threading_base/thread_data.hpp>
#include <hpx/threading_base/thread_init_data.hpp>
#include <hpx/threading_base/thread_pool_base.hpp>
#include <hpx/threading_base/thread_queue_init_parameters.hpp>
#include <hpx/threading_base/threading_base_fwd.hpp>
#if defined(HPX_HAVE_SCHEDULER_LOCAL_STORAGE)
#include <hpx/modules/coroutines.hpp>
#endif

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <iosfwd>
#include <limits>
#include <memory>
#include <mutex>
#include <numeric>
#if defined(HPX_HAVE_NETWORKING)
#include <optional>
#endif
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::threads::policies {

    namespace detail {

        HPX_CXX_CORE_EXPORT enum class polling_status {
            /// Signals that a polling function currently has no more work to do
            idle = 0,

            /// Signals that a polling function still has outstanding work to
            /// poll for
            busy = 1
        };

        /// A function a scheduler calls in every round of the scheduling
        /// loop of each of its workers, while it is registered (see
        /// scheduler_base::add_polling_function), for instance to check for
        /// completed operations of an external library.
        HPX_CXX_CORE_EXPORT struct polling_function
        {
            /// Called with \a context. Returns busy while there is work to
            /// poll for: a worker that sees busy doesn't back off.
            polling_status (*poll)(void* context) = nullptr;

            /// The number of operations still to poll for (or nullptr for
            /// none): a pool with outstanding polling work is not idle.
            std::size_t (*work_count)(void* context) = nullptr;

            void* context = nullptr;
        };
    }    // namespace detail

    /// What a worker was doing when it started a step of its background
    /// work (see scheduler_base::set_background_phase).
    HPX_CXX_CORE_EXPORT enum class background_phase : std::uint8_t {
        /// the worker found no work in the last round of its scheduling loop
        idle = 0,

        /// the worker has run max_busy_loop_count + 1 threads since its last
        /// busy step
        busy = 1
    };

    namespace detail {

        /// The state of one worker for the polling role (see polling_role):
        /// how often it polled the network while it held the role (modulo
        /// 2^32), the phase of its current step of background work, and
        /// whether it holds the role. Only the worker itself changes it.
        HPX_CXX_CORE_EXPORT struct polling_worker_state
        {
            /// Count a poll of the network while the worker holds the role.
            void count_poll() noexcept
            {
                polls.store(polls.load(std::memory_order_relaxed) + 1,
                    std::memory_order_relaxed);
            }

            std::atomic<std::uint32_t> polls{0};
            std::atomic<background_phase> phase{background_phase::idle};
            std::atomic<bool> holds{false};
        };

        /// The choice of the workers of a scheduler that may poll the network
        /// (see scheduler_base::may_poll_network), and the polling role of
        /// polling_workers::load: up to k workers hold it at once. One atomic
        /// counts the holders; a holder knows from its own
        /// polling_worker_state that it holds the role.
        HPX_CXX_CORE_EXPORT class polling_role
        {
        public:
            /// Choose which workers may poll (see polling_workers): all, the
            /// first count of them, or up to count at a time by load (0
            /// means 1). The holders keep the role; more of them than a new
            /// count allows hand it on as they release it.
            void set(
                polling_workers const choice, std::size_t count = 0) noexcept
            {
                if (choice == polling_workers::load)
                {
                    count = (std::max) (count, static_cast<std::size_t>(1));
                }
                count_.store(count, std::memory_order_relaxed);
                choice_.store(choice, std::memory_order_relaxed);
            }

            [[nodiscard]] polling_workers choice() const noexcept
            {
                return choice_.load(std::memory_order_relaxed);
            }

            /// The count given to set: the number of workers that poll
            /// (polling_workers::fixed) or of holders (polling_workers::load).
            [[nodiscard]] std::size_t count() const noexcept
            {
                return count_.load(std::memory_order_relaxed);
            }

            /// Whether the given worker, in the given state, may poll in a
            /// step of its background work. polling_workers::load: if it
            /// holds the role, or in an idle step if it takes it (fewer than
            /// count workers hold it), or in a busy step if fewer than count
            /// workers hold it.
            [[nodiscard]] bool may_poll(
                std::size_t const worker, polling_worker_state& state) noexcept
            {
                switch (choice())
                {
                case polling_workers::fixed:
                    return worker < count();

                case polling_workers::load:
                {
                    if (state.holds.load(std::memory_order_relaxed))
                    {
                        state.count_poll();
                        return true;
                    }
                    return ask(state);
                }

                case polling_workers::all:
                    break;
                }
                return true;
            }

            /// The rounds of scheduling_policy::calibration_pauses_per_round
            /// pauses an idle worker spins when it is refused the role
            /// (hpx.polling_refused_rounds, 0: none). Without them its idle
            /// round is shorter than one with a poll would be, and it steals
            /// that much more often: work moves away from the caches it has
            /// warmed, and the busy workers' queues see more steal attempts.
            /// Set before the workers start.
            void set_refused_rounds(std::uint32_t const rounds) noexcept
            {
                refused_pauses_ =
                    rounds * scheduling_policy::calibration_pauses_per_round;
            }

            [[nodiscard]] std::uint32_t refused_rounds() const noexcept
            {
                return refused_pauses_ /
                    scheduling_policy::calibration_pauses_per_round;
            }

            /// Hand the role on if the worker in the given state holds it.
            void release(polling_worker_state& state) noexcept
            {
                if (state.holds.load(std::memory_order_relaxed))
                {
                    state.holds.store(false, std::memory_order_relaxed);
                    holders_.fetch_sub(1, std::memory_order_relaxed);
                }
            }

            /// How many workers hold the role.
            [[nodiscard]] std::size_t holder_count() const noexcept
            {
                return holders_.load(std::memory_order_relaxed);
            }

            /// The holder count itself, for the tuner (see
            /// scheduler_tuning_counters::watch_polling_role).
            [[nodiscard]] std::atomic<std::uint32_t> const& holders()
                const noexcept
            {
                return holders_;
            }

        private:
            // may_poll for a worker that doesn't hold the role, out of line:
            // in a busy step whether fewer than count workers hold it, in an
            // idle step the take, or the pauses of set_refused_rounds if it
            // is refused (the worker is idle anyway); keeps the code that
            // scheduling_loop inlines to the checks of the choice and of
            // holds
            HPX_CORE_EXPORT bool ask(polling_worker_state& state) noexcept;

            std::atomic<polling_workers> choice_{polling_workers::all};
            // the pauses of an idle worker refused the role (see
            // set_refused_rounds)
            std::uint32_t refused_pauses_ = 0;
            // polling_workers::fixed: the number of workers that poll;
            // polling_workers::load: the number of holders at most
            std::atomic<std::size_t> count_{0};
            // the workers that hold the role
            std::atomic<std::uint32_t> holders_{0};
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// The scheduler_base defines the interface to be implemented by all
    /// scheduler policies
    HPX_CXX_CORE_EXPORT struct scheduler_base
    {
        scheduler_base(scheduler_base const&) = delete;
        scheduler_base(scheduler_base&&) = delete;
        scheduler_base& operator=(scheduler_base const&) = delete;
        scheduler_base& operator=(scheduler_base&&) = delete;

        using pu_mutex_type = std::mutex;

        explicit scheduler_base(std::size_t num_threads,
            char const* description = "",
            thread_queue_init_parameters const& thread_queue_init =
                thread_queue_init_parameters{},
            scheduler_mode mode = scheduler_mode::nothing_special);

        virtual ~scheduler_base() = default;

        threads::thread_pool_base* get_parent_pool() const noexcept
        {
            HPX_ASSERT(parent_pool_ != nullptr);
            return parent_pool_;
        }

        void set_parent_pool(threads::thread_pool_base* p) noexcept
        {
            HPX_ASSERT(parent_pool_ == nullptr);
            parent_pool_ = p;
        }

        /// Set by the owning thread pool: the number of consecutive empty
        /// scheduling loop iterations after which a worker backs off (see
        /// hpx.max_idle_loop_count).
        void set_max_idle_loop_count(std::int64_t count) noexcept
        {
            max_idle_loop_count_ = count;
        }

        [[nodiscard]] std::int64_t get_max_idle_loop_count() const noexcept
        {
            return max_idle_loop_count_;
        }

        /// The number of consecutive empty scheduling loop iterations after
        /// which a worker starts stealing staged tasks (unless fast idle mode
        /// is on, in which case they are stolen right away). This is
        /// max_idle_loop_count / 2, unless the scheduler asked for an earlier
        /// start (see set_steal_staged_threshold).
        [[nodiscard]] std::int64_t get_steal_staged_threshold() const noexcept
        {
            std::int64_t const late_threshold = max_idle_loop_count_ / 2;
            return (std::min) (steal_staged_threshold_, late_threshold);
        }

        /// The number of backoff steps the idle callback keeps the empty
        /// rounds of the scheduling loop for (see idle_round_limit); later
        /// steps use the last.
        static constexpr std::size_t idle_round_steps = 11;

        /// The number of rounds of the scheduling loop before fast idle mode
        /// was tied to the backoff steps: max_idle_loop_count / 1024 was
        /// added to the count of every empty round.
        [[nodiscard]] static constexpr std::int64_t fast_idle_round_cap(
            std::int64_t const max) noexcept
        {
            return max / (1 + max / 1024);
        }

        /// How far the given worker, idle for the given number of empty
        /// rounds of its scheduling loop, has got towards the thresholds
        /// derived from hpx.max_idle_loop_count
        /// (hpx.thread_queue.idle_loop_count_steal_staged, half of
        /// hpx.max_idle_loop_count), in their units. In normal mode that is
        /// the number of rounds. In fast idle mode a round used to add
        /// 1 + max_idle_loop_count / 1024 to the count, and the count
        /// restarted before every backoff step after about 1024 rounds, so
        /// that a worker passed the thresholds in the first part of the rounds
        /// before every step. With a scale the rounds before a step last
        /// about as long as the step (see idle_round_limit), only a few
        /// before the first steps, so the progress is measured by the backoff
        /// instead: the rounds scaled as before until the worker takes its
        /// first step, and past every threshold once it has backed off.
        [[nodiscard]] std::int64_t idle_loop_progress(
            std::size_t num_thread, std::int64_t const rounds) const noexcept
        {
            if (!has_scheduler_mode(
                    policies::scheduler_mode::fast_idle_mode, num_thread))
            {
                return rounds;
            }
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            if (wait_count_data_[num_thread].data_.wait_count.load(
                    std::memory_order_relaxed) != 0)
            {
                return max_idle_loop_count_;
            }
#endif
            return rounds * (1 + max_idle_loop_count_ / 1024);
        }

        /// The number of consecutive empty rounds of the scheduling loop
        /// after which the given worker takes its next backoff step (calls
        /// the idle callback). In normal mode that is the given max
        /// (hpx.max_idle_loop_count). In fast idle mode it is
        /// fast_idle_round_cap(max) before every step, unless a scale is set
        /// (hpx.idle_backoff_rounds_scale, which a tuner may change; 0 by
        /// default, and always for the schedulers without a tuner): then the
        /// rounds before a step last about as long as the step itself, its
        /// nominal period (1, 2, 4 ... us, at most hpx.max_idle_backoff_time)
        /// times the scale. Either way they last at most
        /// hpx.fast_idle_cap_time if that is set, in rounds of the worker at
        /// the rate it measured over its last run of rounds (see
        /// set_idle_rounds_rate); at least 1 and at most
        /// fast_idle_round_cap(max), which is also the limit until the worker
        /// has measured its rate. Called in every empty round.
        [[nodiscard]] std::int64_t idle_round_limit(
            std::size_t num_thread, std::int64_t const max) const noexcept
        {
            if (!has_scheduler_mode(
                    policies::scheduler_mode::fast_idle_mode, num_thread))
            {
                return max;
            }
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            auto const& data = wait_count_data_[num_thread].data_;
            std::uint32_t const count =
                data.wait_count.load(std::memory_order_relaxed);
            std::int32_t const limit = data.round_limits[(std::min) (count,
                static_cast<std::uint32_t>(idle_round_steps - 1))];
            if (limit != 0)
            {
                return limit;
            }
#endif
            return fast_idle_round_cap(max);
        }

#if defined(HPX_HAVE_NETWORKING)
        /// Whether this worker holds the polling sentinel role.
        [[nodiscard]] bool is_polling_sentinel(
            std::size_t const num_thread) const noexcept
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            return wait_count_data_[num_thread].data_.polling_sentinel;
#else
            return false;
#endif
        }
#endif

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        /// The backoff steps the given worker took since it last found work.
        [[nodiscard]] std::uint32_t idle_backoff_count(
            std::size_t const num_thread) const noexcept
        {
            return wait_count_data_[num_thread].data_.wait_count.load(
                std::memory_order_relaxed);
        }

#if defined(HPX_HAVE_NETWORKING)
        /// How long the given worker has been idle in microseconds, if it is
        /// the sentinel and returns to its scheduling loop to poll its
        /// background work; nothing otherwise. Only known if the scheduler
        /// counts for a tuner. Called by the worker itself only.
        [[nodiscard]] std::optional<double> polling_sentinel_idle_time(
            std::size_t const num_thread) const noexcept
        {
            auto const& data = wait_count_data_[num_thread].data_;
            if (!data.polling_sentinel)
            {
                return std::nullopt;
            }
            auto const& timing = sentinel_timing_data_[num_thread].data_;
            if (!timing.sentinel_timed)
            {
                return std::nullopt;
            }
            return timing.sentinel_idle_before +
                std::chrono::duration<double, std::micro>(
                    std::chrono::steady_clock::now() - timing.sentinel_start)
                    .count();
        }

        /// The nominal period the adaptive-spin tuner charges for a period
        /// a polling sentinel stayed awake in the given step. The last step
        /// also counts all later ones, which reach the maximum period.
        [[nodiscard]] static double polling_sentinel_step_period(
            std::uint32_t const step, double const max_period) noexcept
        {
            if (step + 1 >= scheduler_tuning_counters::steps)
            {
                return max_period;
            }
            return (std::min) (std::ldexp(1.0,
                                   static_cast<int>(
                                       (std::min) (step, std::uint32_t(30)))),
                max_period);
        }

        /// Report the complete backoff periods a polling sentinel has stayed
        /// awake through to the tuner, up to now. Called by the worker itself
        /// only.
        template <typename Rules>
        void report_polling_sentinel_periods(
            std::size_t const num_thread, Rules const& rules) const noexcept
        {
            auto& timing = sentinel_timing_data_[num_thread].data_;
            if (!timing.sentinel_timed)
            {
                return;
            }
            auto const now = std::chrono::steady_clock::now();
            while (now >= timing.sentinel_next)
            {
                rules.on_sentinel(num_thread, timing.sentinel_step, false);
                if (timing.sentinel_step + 1 < scheduler_tuning_counters::steps)
                {
                    ++timing.sentinel_step;
                }
                timing.sentinel_next += std::chrono::duration_cast<
                    std::chrono::steady_clock::duration>(
                    std::chrono::duration<double, std::micro>(
                        polling_sentinel_step_period(timing.sentinel_step,
                            rules.max_idle_period(num_thread))));
            }
        }
#endif

        /// Whether fast idle mode was switched on for any worker (by
        /// set_scheduler_mode, add_scheduler_mode or
        /// add_remove_scheduler_mode) since the given worker last asked: an
        /// idle period that ends after that may have begun in normal mode.
        /// Called by the worker itself only.
        [[nodiscard]] bool fast_idle_mode_entered(
            std::size_t const num_thread) const noexcept
        {
            auto& seen = wait_count_data_[num_thread].data_.fast_idle_entries;
            std::uint32_t const entries =
                fast_idle_entries_.load(std::memory_order_acquire);
            if (entries == seen)
            {
                return false;
            }
            seen = entries;
            return true;
        }
#endif

        /// The cap of the rounds before a step in fast idle mode in
        /// microseconds, 0 for none (hpx.fast_idle_cap_time); set by the
        /// pool before its workers start.
        void set_fast_idle_cap_time([[maybe_unused]] double const cap) noexcept
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            fast_idle_cap_time_ = cap;
#endif
        }

        /// Fast idle mode: the rate of the given worker's empty rounds in
        /// rounds per microsecond, measured by its scheduling loop over its
        /// last run of rounds between two backoff steps. Its round limits
        /// follow at its next step (see idle_round_limit). Called by the
        /// worker itself only.
        void set_idle_rounds_rate([[maybe_unused]] std::size_t const num_thread,
            [[maybe_unused]] double const rounds_per_us) noexcept
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            wait_count_data_[num_thread].data_.rounds_per_us = rounds_per_us;
#endif
        }

        /// Called by the scheduling loop when the given worker got work after
        /// rounds empty rounds (0 if right after a backoff step). Nothing
        /// here; a scheduler that counts for a tuner counts it.
        ///
        /// The loop calls it on the worker, each time it got a thread to
        /// run, before it resets the worker's idle backoff: the backoff
        /// count still says how many steps the idle period took, and rounds
        /// how many empty rounds since the last step. Not virtual: the loop
        /// is a template on the scheduler type, so a scheduler hides this
        /// with its own, and the default schedulers pay nothing.
        void on_found_work(std::size_t, std::int64_t) const noexcept {}
#if defined(HPX_HAVE_NETWORKING)
        void on_found_work(std::size_t, std::int64_t,
            bool /*was_polling_sentinel*/) const noexcept
        {
        }
#endif

        std::size_t global_to_local_thread_index(std::size_t n) const
        {
            return n - parent_pool_->get_thread_offset();
        }

        std::size_t local_to_global_thread_index(std::size_t n) const
        {
            return n + parent_pool_->get_thread_offset();
        }

        constexpr char const* get_description() const noexcept
        {
            return description_;
        }

        /// The idle callback of the workers of most schedulers. It uses
        /// idle_step_for and free_pass_after_wake.
        bool idle_callback(std::size_t num_thread);

        /// The idle callback of a scheduler that has scheduling rules of its
        /// own (see local_priority_queue_scheduler): if Rules::tunes_idle,
        /// rules 6 to 9 come from rules, otherwise from idle_step_for and
        /// free_pass_after_wake, as in idle_callback (rule 9 always holds
        /// there). Defined in
        /// detail/idle_callback.hpp, instantiated for fixed_scheduling_rules in
        /// scheduler_base.cpp and for tuned_scheduling_rules in
        /// scheduler_base_tuned.cpp.
        template <typename Rules>
        bool idle_callback_with_rules(
            std::size_t num_thread, Rules const& rules);

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        /// What the given worker does for its next idle backoff period after
        /// count periods without work (rules 6 and 7 of scheduling_policy,
        /// called by idle_callback): the period doubles with every one, up to
        /// hpx.max_idle_backoff_time, and periods shorter than
        /// hpx.min_idle_backoff_time are spent spinning. This uses the
        /// configured values; a scheduler with tunable rules takes them from
        /// its rules instead (see idle_callback_with_rules).
        [[nodiscard]] idle_step idle_step_for(
            std::size_t num_thread, std::uint32_t count) const;

        /// Whether a worker woken up by a notification may steal once without
        /// the early minima of the scheduler (rule 8 of scheduling_policy,
        /// called by idle_callback, as idle_step_for).
        [[nodiscard]] constexpr bool free_pass_after_wake() const noexcept
        {
            return true;
        }
#endif

#if defined(HPX_HAVE_NETWORKING)
        /// Release the idle sentinel role if this worker owns it. A worker
        /// keeps the role across ordinary idle rounds only when it has
        /// background work (see idle_callback), and gives it up when it finds
        /// work, before it suspends, or when it waits for leaving. Other
        /// workers cannot own the role here, so they do not read the
        /// sentinel's cache line.
        void release_idle_sentinel(
            [[maybe_unused]] std::size_t num_thread) noexcept
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            auto& data = wait_count_data_[num_thread].data_;
            if (data.polling_sentinel)
            {
                data.polling_sentinel = false;
                sentinel_timing_data_[num_thread].data_.sentinel_timed = false;
                sentinel_.data_.worker.store(0, std::memory_order_relaxed);
            }
#endif
        }
#endif

        /// Called by a worker thread that found work: clear its idle backoff
        /// count (if set), so that do_some_work does not keep notifying it
        /// while it is busy. Only the worker itself writes here unless the
        /// count is non-zero, keeping its cache line clean otherwise.
        void reset_idle_backoff(
            [[maybe_unused]] std::size_t num_thread) noexcept
        {
#if defined(HPX_HAVE_NETWORKING)
            reset_idle_backoff(num_thread, is_polling_sentinel(num_thread));
#elif defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            auto& count = wait_count_data_[num_thread].data_.wait_count;
            if (count.load(std::memory_order_relaxed) != 0)
            {
                count.store(0, std::memory_order_relaxed);
            }
#endif
        }

#if defined(HPX_HAVE_NETWORKING)
        /// Same, with whether this worker held the polling sentinel role
        /// already read by the scheduling loop, so a busy worker checks it
        /// once per found work.
        void reset_idle_backoff([[maybe_unused]] std::size_t num_thread,
            [[maybe_unused]] bool const was_polling_sentinel) noexcept
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            auto& count = wait_count_data_[num_thread].data_.wait_count;
            if (count.load(std::memory_order_relaxed) != 0)
            {
                count.store(0, std::memory_order_relaxed);
            }

            if (was_polling_sentinel)
            {
                release_idle_sentinel(num_thread);
            }
#endif
        }
#endif

#if defined(HPX_HAVE_NETWORKING)
        /// Called by a worker before it enters its scheduling loop: whether
        /// this worker has background work to run when it is idle (see
        /// scheduling_callbacks::background_). A worker with background work
        /// returns to its scheduling loop instead of spinning through a
        /// backoff period as the sentinel, so that the background work (the
        /// parcelports) runs during the idle period. The spin steps and the
        /// tuner's accounting for them are unchanged.
        void set_has_background_work(
            std::size_t num_thread, bool enabled) noexcept
        {
            background_work_[num_thread] = enabled ? 1 : 0;
        }

        /// Whether the given worker has background work to run when idle.
        [[nodiscard]] bool has_background_work(
            std::size_t num_thread) const noexcept
        {
            return background_work_[num_thread] != 0;
        }
#endif

        /// This function gets called by the thread-manager whenever new work
        /// has been added, allowing the scheduler to reactivate one or more of
        /// possibly idling OS threads
        void do_some_work(std::size_t);

        /// Whether this scheduler wakes up workers for new threads of the
        /// given size itself (in create_thread). Then create_thread and
        /// create_work don't call do_some_work for them.
        [[nodiscard]] bool wakes_up_for(
            [[maybe_unused]] threads::task_size size) const noexcept
        {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
            // The largest size may change while the scheduler runs (see
            // set_wake_one_max_size). The thread created next sees the change
            // (create_thread reads it, and create_thread or create_work again
            // right after it), a thread created at the same time may see
            // either value in each place: woken up twice, or only after the
            // backoff period of a sleeping worker (hpx.max_idle_backoff_time).
            // Unsized threads are handled by the rules whenever the rules are
            // on, if the scheduler says so (see set_wake_one_unsized).
            threads::task_size const max =
                wake_one_max_size_.load(std::memory_order_relaxed);
            if (size == threads::task_size::unknown)
            {
                return wake_one_unsized_ && max != threads::task_size::unknown;
            }
            return size <= max;
#else
            return false;
#endif
        }

        virtual void suspend(std::size_t num_thread);
        virtual void resume(std::size_t num_thread);

        std::size_t select_active_pu(
            std::size_t num_thread, bool allow_fallback = false);

        // allow to access/manipulate states
        std::atomic<hpx::state>& get_state(std::size_t num_thread);
        std::atomic<hpx::state> const& get_state(std::size_t num_thread) const;
        void set_all_states(hpx::state s);
        void set_all_states_at_least(hpx::state s);

        // return whether all states are at least at the given one
        //
        // This and the two functions below read the state of each worker with
        // the given memory order. Use acquire to also see what the workers did
        // before they changed their state.
        bool has_reached_state(hpx::state s,
            std::memory_order order = std::memory_order_relaxed) const;
        bool is_state(hpx::state s,
            std::memory_order order = std::memory_order_relaxed) const;
        std::pair<hpx::state, hpx::state> get_minmax_state(
            std::memory_order order = std::memory_order_relaxed) const;

        ///////////////////////////////////////////////////////////////////////
        // get/set scheduler mode
        scheduler_mode get_scheduler_mode(std::size_t thread_num) const noexcept
        {
            return modes_[thread_num].data_.load(std::memory_order_relaxed);
        }

        // get/set scheduler mode
        bool has_scheduler_mode(
            scheduler_mode mode, std::size_t thread_num) const noexcept
        {
            return (modes_[thread_num].data_.load(std::memory_order_relaxed) &
                       mode) != 0;
        }

        // adjust mode flags before they are stored
        //
        // This hook is invoked by all mode modifying functions below so that
        // flags may be overridden by schedulers that do not support certain
        // operations/modes, or that need to react to changed flags.
        virtual scheduler_mode adjust_scheduler_mode(
            scheduler_mode mode) noexcept
        {
            return mode;
        }

        // set mode flags that control scheduler behaviour
        virtual void set_scheduler_mode(
            scheduler_mode mode, hpx::threads::mask_cref_type pu_mask) noexcept;

        // add a flag to the scheduler mode flags
        void add_scheduler_mode(
            scheduler_mode mode, hpx::threads::mask_cref_type pu_mask) noexcept;

        // remove flag from scheduler mode
        void remove_scheduler_mode(
            scheduler_mode mode, hpx::threads::mask_cref_type pu_mask) noexcept;

        // add flag to scheduler mode
        void add_remove_scheduler_mode(scheduler_mode to_add_mode,
            scheduler_mode to_remove_mode,
            hpx::threads::mask_cref_type pu_mask) noexcept;

        // conditionally add or remove depending on set true/false
        void update_scheduler_mode(scheduler_mode mode, bool set,
            hpx::threads::mask_cref_type pu_mask) noexcept;

        pu_mutex_type& get_pu_mutex(std::size_t num_thread) noexcept
        {
            HPX_ASSERT(num_thread < pu_mtxs_.size());
            return pu_mtxs_[num_thread];
        }

        ///////////////////////////////////////////////////////////////////////
#ifdef HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES
        virtual std::uint64_t get_creation_time(bool reset) = 0;
        virtual std::uint64_t get_cleanup_time(bool reset) = 0;
#endif

#ifdef HPX_HAVE_THREAD_STEALING_COUNTS
        virtual std::int64_t get_num_pending_misses(
            std::size_t num_thread, bool reset) = 0;
        virtual std::int64_t get_num_pending_accesses(
            std::size_t num_thread, bool reset) = 0;

        virtual std::int64_t get_num_stolen_from_pending(
            std::size_t num_thread, bool reset) = 0;
        virtual std::int64_t get_num_stolen_to_pending(
            std::size_t num_thread, bool reset) = 0;
        virtual std::int64_t get_num_stolen_from_staged(
            std::size_t num_thread, bool reset) = 0;
        virtual std::int64_t get_num_stolen_to_staged(
            std::size_t num_thread, bool reset) = 0;
#endif

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
        // Not pure: only schedulers that keep their thread objects in a
        // thread_queue count these, the others (and user schedulers) report 0.
        virtual std::int64_t get_num_stack_allocations(
            std::size_t /* num_thread */, bool /* reset */)
        {
            return 0;
        }
        virtual std::int64_t get_num_stack_cache_overflows(
            std::size_t /* num_thread */, bool /* reset */)
        {
            return 0;
        }
#endif

        virtual std::int64_t get_queue_length(
            std::size_t num_thread = static_cast<std::size_t>(-1)) const = 0;

        // Is there work the given worker could take: in its own queues, in
        // queues all workers share, and, if it may steal, in the queues it
        // steals from? Used by idle workers (see has_visible_work). Schedulers
        // that steal only from some queues (bound threads can't be stolen, NUMA
        // domains limit the victims) should look only at those.
        virtual bool has_work_for(
            std::size_t const num_thread, bool const may_steal) const
        {
            return get_queue_length(num_thread) != 0 ||
                (may_steal &&
                    get_queue_length(static_cast<std::size_t>(-1)) != 0);
        }

        virtual std::int64_t get_thread_count(
            thread_schedule_state state = thread_schedule_state::unknown,
            thread_priority priority = thread_priority::default_,
            std::size_t num_thread = static_cast<std::size_t>(-1),
            bool reset = false) const = 0;

        // Queries whether a given core is idle
        virtual bool is_core_idle(std::size_t num_thread) const = 0;

        // count active background threads
        std::int64_t get_background_thread_count() const noexcept;
        void increment_background_thread_count() noexcept;
        void decrement_background_thread_count() noexcept;

        // The workers of a pool leave the scheduling loop together, once no
        // HPX thread is left: as long as there is one, it may schedule work on
        // the queues of any worker, or wait for work there.
        //
        // A worker whose state tells it to stop, and that sees no thread on any
        // queue, calls wait_for_leaving, stays in the loop, and must not touch
        // any queue or create threads before it has called resume_work. The
        // last one to wait finds all others waiting, so nobody creates or moves
        // threads while it counts them again. If none is left, may_leave
        // returns true from then on. Otherwise wait_for_leaving returns false,
        // and this worker has to go on.
        //
        // abandon_scheduling_loop is for a worker that exits the loop in any
        // other way (on an error).
        void enter_scheduling_loop() noexcept;
        [[nodiscard]] bool wait_for_leaving();
        void resume_work() noexcept;
        [[nodiscard]] bool may_leave() const noexcept
        {
            return (workers_in_loop_.load(std::memory_order_acquire) &
                       all_may_leave) != 0;
        }

        // Called now and then by a waiting worker: does what the last one
        // does, if that one was not able to (see abandon_scheduling_loop).
        // Returns false if this worker has to go on.
        [[nodiscard]] bool check_waiting_workers();

        void abandon_scheduling_loop() noexcept;

        // A thread created from outside the workers (by an OS thread that is
        // not a worker, such as a parcelport's, or by an HPX thread of another
        // pool) can arrive while the workers leave. The pool brackets such a
        // creation with these: begin_outside_creation returns false if no
        // worker is left to run the new thread, and the worker that counts the
        // threads left waits for the creations that have begun, so that it
        // sees their threads.
        [[nodiscard]] bool begin_outside_creation() noexcept;
        void end_outside_creation() noexcept;

        // Enumerate all matching threads
        virtual bool enumerate_threads(
            hpx::function<bool(thread_id_type)> const& f,
            thread_schedule_state state =
                thread_schedule_state::unknown) const = 0;

        virtual void abort_all_suspended_threads() = 0;

        virtual bool cleanup_terminated(bool delete_all) = 0;
        virtual bool cleanup_terminated(
            std::size_t num_thread, bool delete_all) = 0;

        // Release up to max_count dirty stacks of pooled thread objects of
        // this worker's queues (hpx.stacks.unbind_on_reset=3). Returns how
        // many dirty stacks were handled (released, or cleaned without advice
        // where madvise failed); schedulers without pooled stacks have none.
        virtual std::size_t release_dirty_stacks(
            std::size_t /* num_thread */, std::size_t /* max_count */)
        {
            return 0;
        }

        // Called by a worker that has been idle long enough: release the
        // stacks marked as dirty when their threads ended. A few at a time,
        // so that new work waits for one batch at most: stop when none are
        // left, when there is work this worker could take (has_work_for, which
        // also sees work a scheduler holds outside the queues, such as the
        // tasks sent to a work-requesting worker), or after release_per_round
        // stacks (the next idle round continues). may_steal is whether the
        // worker may steal in this round, as for get_next_thread: work in the
        // queues of other workers counts only then, otherwise a worker that
        // doesn't steal would stop releasing whenever any other worker is
        // busy.
        void release_idle_stacks(std::size_t num_thread, bool may_steal)
        {
            constexpr std::size_t release_batch = 8;
            constexpr std::size_t release_per_round = 256;
            for (std::size_t handled = 0; handled < release_per_round;)
            {
                std::size_t const count = release_dirty_stacks(num_thread,
                    (std::min) (release_batch, release_per_round - handled));
                if (count == 0 || has_work_for(num_thread, may_steal))
                    break;
                handled += count;
            }
        }

        virtual void create_thread(
            thread_init_data& data, thread_id_ref_type* id, error_code& ec) = 0;

        virtual void schedule_thread(threads::thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint,
            bool allow_fallback = false,
            thread_priority priority = thread_priority::default_) = 0;

        virtual void schedule_thread_last(threads::thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint,
            bool allow_fallback = false,
            thread_priority priority = thread_priority::default_) = 0;

        // Schedule a thread that was made pending again (see
        // set_thread_state) and wake up workers for it. By default this is
        // schedule_thread followed by do_some_work; a scheduler that wakes up
        // workers by task size itself (see wakes_up_for) may decide by the
        // thread's size instead.
        virtual void schedule_thread_and_wake(threads::thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint,
            bool allow_fallback = false,
            thread_priority priority = thread_priority::default_);

        virtual void destroy_thread(threads::thread_data* thrd) = 0;

        virtual void on_start_thread(std::size_t num_thread) = 0;
        virtual void on_stop_thread(std::size_t num_thread) = 0;

        /// What this scheduler counts for its tuner (see
        /// scheduler_tuning_counters), nullptr if it doesn't count.
        [[nodiscard]] virtual scheduler_tuning_counters const*
        get_tuning_counters() const noexcept
        {
            return nullptr;
        }

        /// The tunable settings of this scheduler (see
        /// scheduler_tuning_parameters), nullptr if it has none.
        [[nodiscard]] virtual scheduler_tuning_parameters const*
        find_tuning_parameters() const noexcept
        {
            return nullptr;
        }

        virtual void on_error(
            std::size_t num_thread, std::exception_ptr const& e) = 0;

#ifdef HPX_HAVE_THREAD_QUEUE_WAITTIME
        virtual std::int64_t get_average_thread_wait_time(
            std::size_t num_thread = std::size_t(-1)) const = 0;
        virtual std::int64_t get_average_task_wait_time(
            std::size_t num_thread = std::size_t(-1)) const = 0;
#endif

        virtual void reset_thread_distribution() noexcept {}

        std::ptrdiff_t get_stack_size(
            threads::thread_stacksize stacksize) const noexcept;

        /// The number of polling functions that can be registered at the
        /// same time (see add_polling_function): the registry fills one
        /// cache line.
        static constexpr std::size_t max_polling_functions = 7;

        /// Register a polling function: from now on every worker calls
        /// \a f->poll in every round of its scheduling loop. Registering
        /// the same \a f again does nothing. \a f is not copied: it has to
        /// stay valid and unchanged while it is registered, and until no
        /// worker calls it anymore after it was removed (a worker that has
        /// started a round before the removal may still call it once). The
        /// function has to be cheap and must not block or suspend, as it
        /// runs on the worker's OS thread. Throws hpx::exception
        /// (bad_parameter) if max_polling_functions others are registered.
        void add_polling_function(detail::polling_function const* f);

        /// Remove the polling function \a f (see add_polling_function), if
        /// it is registered.
        void remove_polling_function(detail::polling_function const* f);

        /// Call the registered polling functions (see add_polling_function):
        /// busy if one of them is. Called in every round of the scheduling
        /// loop: with no function registered it is one load and a branch.
        detail::polling_status custom_polling_function() const
        {
            std::uint32_t const active =
                polling_.data_.active.load(std::memory_order_relaxed);
            if (HPX_LIKELY(active == 0))
            {
                return detail::polling_status::idle;
            }
            return call_polling_functions(active);
        }

        /// The sum of the work counts of the registered polling functions.
        std::size_t get_polling_work_count() const
        {
            std::uint32_t const active =
                polling_.data_.active.load(std::memory_order_relaxed);
            if (HPX_LIKELY(active == 0))
            {
                return 0;
            }
            return count_polling_work(active);
        }

        /// Choose which workers may poll the network (hpx.polling_workers):
        /// all of them, the first \a count of them (polling_workers::fixed),
        /// or up to \a count at a time by load (polling_workers::load). May
        /// be called while the workers run (see detail::polling_role::set).
        void set_polling_workers(
            polling_workers const choice, std::size_t const count = 0) noexcept
        {
            polling_role_.data_.set(choice, count);
        }

        /// The current choice of set_polling_workers.
        [[nodiscard]] polling_workers get_polling_workers() const noexcept
        {
            return polling_role_.data_.choice();
        }

        /// The count of the current choice of set_polling_workers: the number
        /// of workers that poll (polling_workers::fixed) or of holders of the
        /// polling role (polling_workers::load).
        [[nodiscard]] std::size_t get_polling_workers_count() const noexcept
        {
            return polling_role_.data_.count();
        }

        /// Called by the scheduling loop of the given worker before each
        /// step of its background work. Only polling_workers::load looks at
        /// it; otherwise this is one load and a branch.
        void set_background_phase(
            std::size_t const num_thread, background_phase const phase) noexcept
        {
            if (get_polling_workers() == polling_workers::load)
            {
                polling_states_[num_thread].data_.phase.store(
                    phase, std::memory_order_relaxed);
            }
        }

        /// Called by the given worker when it starts a busy step of its
        /// background work (every max_busy_loop_count + 1 threads it runs),
        /// before it goes to sleep or is suspended, and when it leaves its
        /// scheduling loop: hand the polling role on if this worker holds it.
        /// A holder that finds work keeps the role until then. Otherwise this
        /// is one load of the worker's own state and a branch.
        void release_polling_role(std::size_t const num_thread) noexcept
        {
            polling_role_.data_.release(polling_states_[num_thread].data_);
        }

        /// Whether the given worker may poll the network in the step of its
        /// background work it is about to run (the answer is passed to the
        /// network background work, which then only flushes its buffers if
        /// it is false), see detail::polling_role.
        [[nodiscard]] bool may_poll_network(
            std::size_t const num_thread) noexcept
        {
            return polling_role_.data_.may_poll(
                num_thread, polling_states_[num_thread].data_);
        }

        /// Whether the given worker holds the polling role.
        [[nodiscard]] bool holds_polling_role(
            std::size_t const num_thread) const noexcept
        {
            return polling_states_[num_thread].data_.holds.load(
                std::memory_order_relaxed);
        }

        /// How often the holders of the polling role polled the network,
        /// summed over the workers, modulo 2^32 (the difference of two
        /// readings is the polls between them).
        [[nodiscard]] std::uint32_t get_polling_role_polls() const noexcept
        {
            return std::accumulate(polling_states_.begin(),
                polling_states_.end(), std::uint32_t(0),
                [](std::uint32_t const sum, auto const& state) {
                    return static_cast<std::uint32_t>(sum +
                        state.data_.polls.load(std::memory_order_relaxed));
                });
        }

        /// How many workers hold the polling role.
        [[nodiscard]] std::size_t get_polling_role_holder_count() const noexcept
        {
            return polling_role_.data_.holder_count();
        }

        /// The holder count of the polling role, for the tuner (see
        /// scheduler_tuning_counters::watch_polling_role).
        [[nodiscard]] std::atomic<std::uint32_t> const&
        get_polling_role_holders() const noexcept
        {
            return polling_role_.data_.holders();
        }

        // almost all schedulers support direct execution
        virtual bool supports_direct_execution() const noexcept
        {
            return true;
        }

        // Called by a thread running on the given worker before it runs another
        // task directly (see thread_execution_hint::run_as_child), as the
        // worker doesn't get back to its scheduling loop in the meantime. Only
        // schedulers that rely on steal requests need to do anything.
        virtual void handle_steal_requests(std::size_t /*num_thread*/) noexcept
        {
        }

    protected:
        // allow derived schedulers to start stealing staged tasks earlier than
        // after max_idle_loop_count / 2 empty scheduling loop iterations
        void set_steal_staged_threshold(std::int64_t count) noexcept
        {
            steal_staged_threshold_ = count;
        }

        // the scheduler mode, protected from false sharing
        std::vector<util::aligned_line_data<std::atomic<scheduler_mode>>>
            modes_;

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        // support for suspension on idle queues
        double max_idle_backoff_time_;
        // fast idle mode: the cap of the rounds before a step in
        // microseconds, 0 for none (hpx.fast_idle_cap_time, the pool's)
        double fast_idle_cap_time_ = 0.0;
        // how often fast idle mode was switched on (see
        // fast_idle_mode_entered)
        std::atomic<std::uint32_t> fast_idle_entries_{0};
        // shorter backoff periods are spent spinning, see idle_callback
        double min_idle_backoff_time_;
        // spin rounds per microsecond, measured at startup
        double spin_rounds_per_us_;
        // spin rounds between two looks at the queues to steal from
        std::uint64_t idle_backoff_steal_check_rounds_;
        struct idle_backoff_data
        {
            // the backoff steps taken since the worker last found work
            std::atomic<std::uint32_t> wait_count{0};
            // set when this worker was woken by a notification: it may steal
            // once without the early minima (only the worker itself reads and
            // writes it)
            bool free_pass = false;
#if defined(HPX_HAVE_NETWORKING)
            // Set while this worker is the sentinel and returns to its
            // scheduling loop to poll its background work (see
            // idle_callback). Only the worker itself reads and writes it, so
            // a busy worker doesn't have to look at sentinel_, which is
            // written for every queued thread.
            bool polling_sentinel = false;
#endif
            // Fast idle mode: the empty rounds of the scheduling loop before
            // each step, by wait_count (the last one for all later steps), 0
            // until the worker has measured its rate (see idle_round_limit).
            // Next to wait_count, as the loop reads both in every empty
            // round. Only the worker itself reads and writes them and the
            // rest below.
            std::array<std::int32_t, idle_round_steps> round_limits{};
            // the worker's rounds per microsecond over its last measured run
            // of rounds (0 until then, see set_idle_rounds_rate), and what
            // the limits were made with: the rate, the scale, the maximum
            // period and the cap (us)
            double rounds_per_us = 0.0;
            double limits_rate = 0.0;
            float rounds_scale = 1.0f;
            double limits_max_period = 0.0;
            double limits_cap = 0.0;
            // fast_idle_entries_ when the worker last asked (see
            // fast_idle_mode_entered)
            mutable std::uint32_t fast_idle_entries = 0;

            pu_mutex_type wait_mtx;
            std::condition_variable wait_cond;
        };

        // Make the round limits of a worker that has measured its rate again
        // if the rate changed by more than a sixteenth since they were made,
        // or the scale, the maximum period or the cap (us, 0 for none)
        // changed.
        void refresh_idle_round_limits(idle_backoff_data& data, float scale,
            double max_period, double cap) const noexcept;
        std::vector<util::aligned_line_data<idle_backoff_data>>
            wait_count_data_;
#if defined(HPX_HAVE_NETWORKING)
        // for a tuner: whether the time of the polling sentinel is running,
        // when it started, the time (us) of the backoff steps the worker
        // took before that, and the step and time its next period ends.
        // Kept apart from idle_backoff_data so a busy worker does not touch
        // it.
        struct sentinel_timing_data
        {
            bool sentinel_timed = false;
            std::chrono::steady_clock::time_point sentinel_start;
            std::chrono::steady_clock::time_point sentinel_next;
            double sentinel_idle_before = 0.0;
            std::uint32_t sentinel_step = 0;
        };
        mutable std::vector<util::aligned_line_data<sentinel_timing_data>>
            sentinel_timing_data_;
#endif

        // Set by schedulers that wake up workers for new threads up to this
        // size themselves (rule 1 of scheduling_policy), see wakes_up_for;
        // unknown for the others. A scheduler with a tuner sets it again
        // whenever its tuner may have changed the setting
        // (hpx.scheduler_policy.wake_one_max_size).
        std::atomic<threads::task_size> wake_one_max_size_{
            threads::task_size::unknown};
        static_assert(std::atomic<threads::task_size>::is_always_lock_free);

        void set_wake_one_max_size(threads::task_size const size) noexcept
        {
            wake_one_max_size_.store(size, std::memory_order_relaxed);
        }

        // Set by schedulers whose rules handle unsized threads too
        // (hpx.scheduler_policy.wake_one_unsized), once at construction: then
        // wakes_up_for is true for them as long as wake_one_max_size_ isn't
        // unknown. Without it, unsized threads wake up workers through
        // do_some_work.
        bool wake_one_unsized_ = false;

        void set_wake_one_unsized(bool const value) noexcept
        {
            wake_one_unsized_ = value;
        }

        // one bit per worker that announced it is going to sleep
        std::vector<util::aligned_line_data<std::atomic<std::uint64_t>>>
            sleep_mask_;
        std::atomic<std::size_t> wake_start_{0};

        // the number of idle workers that spin for a short backoff period
        // (see idle_callback); they find new work without being woken up
        util::aligned_line_data<std::atomic<std::size_t>> spinning_workers_{0};

        // The sentinel: one idle worker that would go to sleep spins instead,
        // for as long as it would have slept (see idle_callback). worker is the
        // number of that worker plus one (0 if there is none), new_threads
        // counts the threads queued while it spins, so that it looks at the
        // queues of the others right after one arrives. Both are on one cache
        // line: a worker that queues a thread reads worker and, if there is a
        // sentinel, increments new_threads. The sentinel isn't counted in
        // spinning_workers_, so a worker that queues small threads for itself
        // still wakes up a sleeper (see has_spinning_worker).
        struct idle_sentinel_data
        {
            std::atomic<std::size_t> worker{0};
            std::atomic<std::uint64_t> new_threads{0};
        };
        util::aligned_line_data<idle_sentinel_data> sentinel_;

        // tell the sentinel, if there is one, that a thread was queued
        void signal_sentinel() noexcept
        {
            auto& data = sentinel_.data_;
            if (data.worker.load(std::memory_order_relaxed) != 0)
            {
                data.new_threads.fetch_add(1, std::memory_order_relaxed);
            }
        }

        void notify_worker(std::size_t i);
        bool has_visible_work(std::size_t num_thread) const;
        // returns whether the sentinel found work before the period ended
        bool spin_as_sentinel(std::size_t num_thread, idle_step const& step);

        // Is an idle worker spinning, so that it will probably find work queued
        // before this call without being woken up? Call it after queuing the
        // work.
        bool has_spinning_worker() const noexcept
        {
            // No fence between queuing the work and this load: it would run for
            // each small thread a worker queues for itself (see idle_callback
            // for the one it would pair with). Without it, this may still see a
            // worker spinning that has just stopped and missed the new work,
            // and then nobody is woken up. That work waits for its caller, for
            // the next look for work of that worker, or for a sleeper's backoff
            // period to end (at most max_idle_backoff_time), and is never lost.
            return spinning_workers_.data_.load(std::memory_order_relaxed) != 0;
        }

        // Does an idle worker spin as the sentinel (see spin_as_sentinel)? Not
        // counted by has_spinning_worker; read only to count events.
        bool has_sentinel() const noexcept
        {
            return sentinel_.data_.worker.load(std::memory_order_relaxed) != 0;
        }

        // Wake up one sleeping worker (one that announced itself in
        // sleep_mask_), the given one if it sleeps, otherwise the next one
        // after it. Returns whether a worker was woken up.
        bool wake_one(std::size_t hint);

        // Wake up the given worker if it sleeps. Returns whether it did.
        bool wake_if_sleeping(std::size_t num_thread);

        // may this worker ignore the early stealing minima once?
        bool has_free_pass(std::size_t num_thread) const noexcept
        {
            return wait_count_data_[num_thread].data_.free_pass;
        }
        void clear_free_pass(std::size_t num_thread) noexcept
        {
            // write only if set: other workers read this cache line
            bool& free_pass = wait_count_data_[num_thread].data_.free_pass;
            if (free_pass)
                free_pass = false;
        }
#endif

        // support for suspension of pus
        std::vector<pu_mutex_type> suspend_mtxs_;
        std::vector<std::condition_variable> suspend_conds_;

        std::vector<pu_mutex_type> pu_mtxs_;

        std::vector<util::aligned_line_data<std::atomic<hpx::state>>> states_;
        char const* description_;

        thread_queue_init_parameters thread_queue_init_;

        // see set_max_idle_loop_count and get_steal_staged_threshold
        std::int64_t max_idle_loop_count_ = HPX_IDLE_LOOP_COUNT_MAX;
        std::int64_t steal_staged_threshold_ =
            (std::numeric_limits<std::int64_t>::max)();

        // the pool that owns this scheduler
        threads::thread_pool_base* parent_pool_;

        std::atomic<std::int64_t> background_thread_count_;

#if defined(HPX_HAVE_NETWORKING)
        // whether a worker runs background work when idle (see
        // set_has_background_work), one entry per worker, written by the
        // worker before it enters its scheduling loop
        std::vector<unsigned char> background_work_;
#endif

        // See wait_for_leaving and begin_outside_creation. All of these are in
        // one word, so that their changes are in one modification order:
        //
        // - the number of workers in the scheduling loop that don't wait for
        //   leaving it (16 bits)
        // - whether all workers may leave (1 bit)
        // - the creations from outside the workers that have begun (23 bits)
        // - a count that changes whenever a waiting worker goes on or a
        //   creation from outside ends, i.e. when there may be new threads (24
        //   bits, it may wrap around)
        //
        // Workers change it when they enter or leave the loop and, while the
        // pool is stopping, when they see that no thread is left or that there
        // are threads again, but never for each thread they run.
        static constexpr std::uint64_t workers_in_loop_mask = 0xffff;
        static constexpr std::uint64_t all_may_leave = std::uint64_t(1) << 16;
        static constexpr std::uint64_t outside_creation_unit = std::uint64_t(1)
            << 17;
        static constexpr std::uint64_t change_unit = std::uint64_t(1) << 40;
        static constexpr std::uint64_t outside_creations_mask =
            change_unit - outside_creation_unit;
        std::atomic<std::uint64_t> workers_in_loop_{0};

        // Which workers may poll the network, and the polling role (see
        // set_polling_workers). On a cache line of its own: every worker
        // reads the choice for every thread it finds, the word changes only
        // under polling_workers::load.
        util::aligned_line_data<detail::polling_role> polling_role_;

        // each worker's state for the polling role (see
        // detail::polling_worker_state), changed only by the worker
        std::vector<util::aligned_line_data<detail::polling_worker_state>>
            polling_states_;

        // The registered polling functions (see add_polling_function): a bit
        // per occupied slot and the functions. Every worker reads them in
        // every round of its scheduling loop, so they are on a cache line of
        // their own, apart from the data around them that changes often.
        // They also start a memory page of their own, followed by the
        // derived scheduler's members that are read all the time: frequent
        // writes to a cache line make the other lines of the same page miss
        // more often (probably through the L2 streamer, which works within a
        // page), and the members above (spinning_workers_, sentinel_,
        // wake_start_) are written while the workers run.
        struct polling_registry
        {
            std::atomic<std::uint32_t> active{0};
            std::array<std::atomic<detail::polling_function const*>,
                max_polling_functions>
                functions{};
        };
        alignas(util::memory_page_size)
            util::aligned_line_data<polling_registry> polling_;

        // serializes the changes of the registry
        std::mutex polling_mtx_;

    private:
        detail::polling_status call_polling_functions(
            std::uint32_t active) const;
        std::size_t count_polling_work(std::uint32_t active) const;

    protected:
#if defined(HPX_HAVE_SCHEDULER_LOCAL_STORAGE)
    public:
        // manage scheduler-local data
        coroutines::detail::tss_data_node* find_tss_data(void const* key);
        void add_new_tss_node(void const* key,
            std::shared_ptr<coroutines::detail::tss_cleanup_function> const&
                func,
            void* tss_data);
        void erase_tss_node(void const* key, bool cleanup_existing);
        void* get_tss_data(void const* key);
        void set_tss_data(void const* key,
            std::shared_ptr<coroutines::detail::tss_cleanup_function> const&
                func,
            void* tss_data, bool cleanup_existing);

    protected:
        std::shared_ptr<coroutines::detail::tss_storage> thread_data_;
#endif

    private:
        bool worker_matches_pu_mask(std::size_t worker_idx,
            hpx::threads::mask_cref_type pu_mask) const noexcept;

        template <typename F>
        void apply_to_matching_modes(
            hpx::threads::mask_cref_type pu_mask, F&& f) noexcept;

        void count_fast_idle_entry(scheduler_mode mode) noexcept;
    };

    // see scheduler_base.cpp and scheduler_base_tuned.cpp
    extern template HPX_CORE_EXPORT bool
    scheduler_base::idle_callback_with_rules<fixed_scheduling_rules>(
        std::size_t, fixed_scheduling_rules const&);
    extern template HPX_CORE_EXPORT bool
    scheduler_base::idle_callback_with_rules<tuned_scheduling_rules>(
        std::size_t, tuned_scheduling_rules const&);

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::ostream& operator<<(
        std::ostream& os, scheduler_base const& scheduler);
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
