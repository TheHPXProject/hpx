//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The definition of scheduler_base::idle_callback_with_rules, included only by
// the source files that instantiate it (scheduler_base.cpp for
// fixed_scheduling_rules, scheduler_base_tuned.cpp for tuned_scheduling_rules).

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/threading_base/scheduler_base.hpp>
#include <hpx/threading_base/scheduler_mode.hpp>
#include <hpx/threading_base/scheduling_policy.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#endif

namespace hpx::threads::policies {

#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
    namespace detail {

        // one round of the spin of idle_callback, without its look at the
        // queues
        HPX_FORCEINLINE void spin_round() noexcept
        {
            for (std::uint32_t i = 0;
                i != scheduling_policy::calibration_pauses_per_round; ++i)
            {
                HPX_SMT_PAUSE;
            }
        }

        // A round of another number of pauses, for a scheduler that tunes it
        // (hpx.idle_backoff_spin_round_pauses). The rate is measured with
        // rounds of spin_round, so the number of rounds is scaled by the number
        // of pauses (see scheduling_policy::idle_step_for). Out of line, so
        // that the spin with the default rounds stays as it is.
        HPX_NOINLINE inline void spin_round(std::uint32_t const pauses) noexcept
        {
            for (std::uint32_t i = 0; i != pauses; ++i)
            {
                HPX_SMT_PAUSE;
            }
        }

        // Spin for the rounds of step, or until there is work: the own queues
        // are looked at every round, the queues to steal from every
        // step.steal_check_rounds rounds. Inlined into idle_callback, as it was
        // while it was local to scheduler_base.cpp: a call here would be made
        // every time an idle worker starts to spin. Returns why the spin ended:
        // a thread showed up in the worker's own queues, a victim had work to
        // steal, or the rounds of the step ran out. The scheduler reports it to
        // a tuner (see idle_spin_end); without a tuner the value is not used.
        template <typename Round, typename HasOwnWork, typename HasVisibleWork>
        HPX_FORCEINLINE idle_spin_end spin(idle_step const& step, Round&& round,
            HasOwnWork&& has_own_work, HasVisibleWork&& has_visible_work)
        {
            for (std::uint64_t i = 1; i <= step.spin_rounds; ++i)
            {
                round();
                if (has_own_work())
                {
                    return idle_spin_end::own_work;
                }
                if (i % step.steal_check_rounds == 0 && has_visible_work())
                {
                    return idle_spin_end::work_to_steal;
                }
            }
            return idle_spin_end::ran_out;
        }

        // For a tuner, the step in which an idle period of a worker that
        // sleeps at once (rule 7 without a spin) would have ended otherwise:
        // its earlier periods (count of them) ran out, the current one
        // started at start.
        template <typename Rules>
        std::uint32_t step_of_period(Rules const& rules,
            std::size_t const worker, std::uint32_t const count,
            idle_step const& step,
            std::chrono::steady_clock::time_point const start) noexcept
        {
            double const current = std::chrono::duration<double, std::micro>(
                std::chrono::steady_clock::now() - start)
                                       .count();
            return rules.step_of_idle_time(worker,
                static_cast<double>(count) *
                        static_cast<double>(step.period.count()) +
                    current);
        }
    }    // namespace detail
#endif

    template <typename Rules>
    bool scheduler_base::idle_callback_with_rules(
        [[maybe_unused]] std::size_t num_thread,
        [[maybe_unused]] Rules const& rules)
    {
#if defined(HPX_HAVE_THREAD_MANAGER_IDLE_BACKOFF)
        if (modes_[num_thread].data_.load(std::memory_order_relaxed) &
            policies::scheduler_mode::enable_idle_backoff)
        {
            HPX_TRACING_MARK_EVENT("idle_callback");
            // Put this thread to sleep for some time, additionally it gets
            // woken up on new work.

            auto& data = wait_count_data_[num_thread].data_;

            // going to sleep again ends a free pass
            data.free_pass = false;

            std::unique_lock<pu_mutex_type> l(data.wait_mtx, std::try_to_lock);
            if (!l)
            {
                return false;
            }

            // the backoff period and whether to spin or sleep through it
            // (see idle_step_for)
            std::uint32_t const count =
                data.wait_count.fetch_add(1, std::memory_order_relaxed);
            idle_step const step = [&] {
                if constexpr (Rules::tunes_idle)
                {
                    return rules.idle_step_for(
                        num_thread, count, spin_rounds_per_us_);
                }
                else
                {
                    return idle_step_for(num_thread, count);
                }
            }();

            // fast idle mode: the rounds of the scheduling loop before the
            // next steps (see idle_round_limit), made again when the rate the
            // loop measured changed, or a tuner changed their scale, the
            // maximum period or the cap
            if (modes_[num_thread].data_.load(std::memory_order_relaxed) &
                policies::scheduler_mode::fast_idle_mode)
            {
                if constexpr (Rules::tunes_idle)
                {
                    refresh_idle_round_limits(data,
                        rules.idle_rounds_scale(num_thread),
                        rules.max_idle_period(num_thread),
                        rules.fast_idle_cap_time());
                }
                else
                {
                    // no scale: the old count, at most the cap
                    refresh_idle_round_limits(data, 0.0f,
                        max_idle_backoff_time_, fast_idle_cap_time_);
                }
            }

            // A spinning worker is awake: it is not announced in sleep_mask_,
            // and it leaves as soon as it sees work. do_some_work may still
            // reset its count and notify it, which is harmless.
            if (step.spin_rounds != 0)
            {
                l.unlock();
#if defined(HPX_HAVE_NETWORKING)
                // A polling sentinel spins only if do_some_work has reset its
                // count: its backoff starts over, and so does the time below.
                // Otherwise a spin that finds work would be counted twice.
                if constexpr (Rules::counts)
                {
                    sentinel_timing_data_[num_thread].data_.sentinel_timed =
                        false;
                }
#endif
                spinning_workers_.data_.fetch_add(1, std::memory_order_relaxed);
                auto const has_own_work = [&] {
                    return get_queue_length(num_thread) != 0;
                };
                auto const has_work_to_steal = [&] {
                    return has_visible_work(num_thread);
                };
                // why the spin ended, used only to count it for a tuner
                [[maybe_unused]] idle_spin_end end;
                if (step.pauses_per_round ==
                    scheduling_policy::calibration_pauses_per_round)
                {
                    end = detail::spin(
                        step, [] { detail::spin_round(); }, has_own_work,
                        has_work_to_steal);
                }
                else
                {
                    end = detail::spin(
                        step,
                        [pauses = step.pauses_per_round] {
                            detail::spin_round(pauses);
                        },
                        has_own_work, has_work_to_steal);
                }
                // how the spin ended, for a tuner; outside of the spin, so
                // it costs no round
                if constexpr (Rules::counts)
                {
                    rules.on_spin_end(num_thread, count, end);
                }

                // No fence after leaving the spin. A seq_cst fence here, paired
                // with one in has_spinning_worker, would make sure that either
                // a worker that queues small work for itself sees this one
                // leave (and wakes up a sleeper) or this one sees the work when
                // it looks for work next. The fence on the other side would run
                // for each such thread, so both are gone (see wake_one).
                // Without them, the worker that queued the thread may still
                // count this one as spinning while this one misses the thread.
                // The thread is not lost: its caller runs it once it gets to
                // it, and this worker finds it in its next look for work or
                // after its next backoff period (at most
                // max_idle_backoff_time).
                spinning_workers_.data_.fetch_sub(1, std::memory_order_relaxed);
                return true;
            }

            // A worker that would go to sleep becomes the sentinel if there is
            // none, and spins through the period instead (see
            // spin_as_sentinel). So one idle worker stays awake: a new thread
            // is found within a round instead of after a wake up, which takes a
            // few microseconds on Linux and up to the resolution of the timer,
            // a millisecond or more, on Windows. With tunable rules the pool
            // may have turned this off (rule 9,
            // hpx.scheduler_policy.idle_sentinel), so the worker goes to
            // sleep; the fixed rules always look for the sentinel.
            bool may_become_sentinel = true;
            if constexpr (Rules::tunes_idle)
            {
                may_become_sentinel = rules.idle_sentinel();
            }

#if defined(HPX_HAVE_NETWORKING)
            // The pool may have turned the sentinel off: a polling sentinel
            // gives the role up before it goes to sleep.
            if (data.polling_sentinel && !may_become_sentinel)
            {
                if constexpr (Rules::counts)
                {
                    report_polling_sentinel_periods(num_thread, rules);
                }
                release_idle_sentinel(num_thread);
            }
#endif

            std::size_t no_sentinel = 0;
#if defined(HPX_HAVE_NETWORKING)
            bool const background_work = has_background_work(num_thread);
            if (may_become_sentinel &&
                (data.polling_sentinel ||
                    sentinel_.data_.worker.compare_exchange_strong(no_sentinel,
                        num_thread + 1, std::memory_order_relaxed)))
#else
            if (may_become_sentinel &&
                sentinel_.data_.worker.compare_exchange_strong(
                    no_sentinel, num_thread + 1, std::memory_order_relaxed))
#endif
            {
                l.unlock();
#if defined(HPX_HAVE_NETWORKING)
                if (background_work)
                {
                    // Return to the scheduling loop instead of spinning
                    // through the period as the sentinel: the loop runs the
                    // background work, which polls the parcelports, in every
                    // empty round. Keep the sentinel role so the other
                    // workers can go to sleep; it is given up in
                    // reset_idle_backoff() once this worker finds work, before
                    // it suspends, and when it waits for leaving.
                    //
                    // The step count goes on, but the steps don't last their
                    // periods anymore. For a tuner, count the backoff periods
                    // the worker stays awake through as they complete; the
                    // scheduler's on_found_work counts the period the work
                    // ends in by the time the worker was idle.
                    if constexpr (Rules::counts)
                    {
                        auto& timing = sentinel_timing_data_[num_thread].data_;
                        if (!timing.sentinel_timed)
                        {
                            auto const now = std::chrono::steady_clock::now();
                            timing.sentinel_idle_before =
                                rules.sleeps_at_once(num_thread) ?
                                static_cast<double>(count) *
                                    static_cast<double>(step.period.count()) :
                                rules.idle_time_before_step(num_thread, count);
                            timing.sentinel_start = now;
                            timing.sentinel_step =
                                rules.sleeps_at_once(num_thread) ?
                                static_cast<std::uint32_t>(
                                    scheduler_tuning_counters::steps - 1) :
                                (std::min) (count,
                                    static_cast<std::uint32_t>(
                                        scheduler_tuning_counters::steps - 1));
                            timing.sentinel_next = now +
                                std::chrono::duration_cast<
                                    std::chrono::steady_clock::duration>(
                                    std::chrono::duration<double, std::micro>(
                                        polling_sentinel_step_period(
                                            timing.sentinel_step,
                                            rules.max_idle_period(
                                                num_thread))));
                            timing.sentinel_timed = true;
                        }
                        else
                        {
                            // Count the periods that have completed since
                            // the last look, so the tuner sees the time the
                            // polling sentinel stayed awake.
                            report_polling_sentinel_periods(num_thread, rules);
                        }
                    }
                    data.polling_sentinel = true;
                    return true;
                }
#endif

                // a period spun through as the sentinel instead of sleeping;
                // without a spin it is counted in the step it would have
                // ended in otherwise (see detail::step_of_period)
                if constexpr (Rules::counts)
                {
                    if (rules.sleeps_at_once(num_thread))
                    {
                        auto const start = std::chrono::steady_clock::now();
                        bool const found = spin_as_sentinel(num_thread, step);
                        rules.on_sentinel(num_thread,
                            detail::step_of_period(
                                rules, num_thread, count, step, start),
                            found);
                    }
                    else
                    {
                        bool const found = spin_as_sentinel(num_thread, step);
                        rules.on_sentinel(num_thread, count, found);
                    }
                }
                else
                {
                    spin_as_sentinel(num_thread, step);
                }
                return true;
            }

            // Announce, then check for work once more. There is no fence
            // between the two: it would only help together with a fence in
            // wake_one and wake_if_sleeping, on the path of every new nano and
            // small thread (see wake_one for why that one is gone). Without
            // them, the announcement may become visible only after the check
            // has read the queues, so a thread queued at the same time can be
            // missed by both sides: the worker that queued it does not see this
            // worker in the sleep mask, and this worker does not see the
            // thread. This worker then sleeps for the period it has computed
            // (at most max_idle_backoff_time) and finds the thread when it
            // wakes up, unless another worker has run it by then. The check
            // still finds work that was queued before this worker got here, so
            // the window is only as long as the announcement takes to become
            // visible. do_some_work accepts the same race.
            std::uint64_t const bit = std::uint64_t(1) << (num_thread % 64);
            auto& word = sleep_mask_[num_thread / 64].data_;
            word.fetch_or(bit, std::memory_order_relaxed);

            // The three ways a period that is slept through ends, counted for a
            // tuner: work showed up before the wait, so the worker doesn't wait
            // at all; a new thread woke it up (a notification); or the period
            // ran out.
            if (has_visible_work(num_thread))
            {
                if constexpr (Rules::counts)
                {
                    rules.on_work_before_sleep(num_thread, count);
                }
            }
            else
            {
                if constexpr (Rules::counts)
                {
                    rules.on_going_to_sleep(num_thread, count);
                }

                // a sleeping worker doesn't poll: another idle worker takes
                // the polling role
                release_polling_role(num_thread);

                // without a spin the period is the longest one, and a tuner
                // counts it by how long the worker slept
                [[maybe_unused]] bool timed = false;
                [[maybe_unused]] std::chrono::steady_clock::time_point start;
                if constexpr (Rules::counts)
                {
                    timed = rules.sleeps_at_once(num_thread);
                    if (timed)
                    {
                        start = std::chrono::steady_clock::now();
                    }
                }

                bool const notified =
                    data.wait_cond.wait_for(l, step.period) ==    //-V1089
                    std::cv_status::no_timeout;
                if (notified)
                {
                    // reset counter if thread was woken up
                    data.wait_count.store(0, std::memory_order_relaxed);
                    if constexpr (Rules::tunes_idle)
                    {
                        data.free_pass = rules.free_pass_after_wake();
                    }
                    else
                    {
                        data.free_pass = free_pass_after_wake();
                    }
                }

                if constexpr (Rules::counts)
                {
                    rules.on_woken_up(num_thread,
                        timed ? detail::step_of_period(
                                    rules, num_thread, count, step, start) :
                                count,
                        notified);
                }
            }

            // withdraw the announcement if nobody claimed it
            word.fetch_and(~bit, std::memory_order_relaxed);
            return true;
        }
#endif
        return false;
    }
}    // namespace hpx::threads::policies
