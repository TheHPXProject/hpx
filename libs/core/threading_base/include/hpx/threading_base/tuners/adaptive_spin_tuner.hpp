//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file adaptive_spin_tuner.hpp
/// \brief The tuner that learns the idle spin time of each worker from how
///        long its idle periods were (adaptive_spin_tuner, registered as
///        "adaptive-spin").

#pragma once

#include <hpx/config.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <chrono>
#include <span>
#include <string_view>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::threads::policies {

    /// A tuner part (see scheduler_tuner_part) that sets the spin time of each
    /// worker (hpx.min_idle_backoff_time) from how long its idle periods were.
    /// Registered as "adaptive-spin" (see
    /// hpx.scheduler_tuner.adaptive-spin.wake_cost and
    /// hpx.scheduler_tuner.adaptive-spin.spin_weight).
    ///
    /// An idle worker backs off in steps of 1, 2, 4, ... microseconds; it spins
    /// through the steps shorter than the spin time and sleeps through the
    /// others. Spinning costs the time the worker spins; sleeping costs the
    /// time it takes to wake the worker up again once there is work (the wake
    /// cost), which on most systems is more than the short steps last. Which is
    /// cheaper depends on how long the idle periods are: the scheduler counts
    /// in which step a worker's spin found work, in which step a notification
    /// woke up a sleeping worker, and in which step the sentinel, spinning
    /// instead of sleeping, found work
    /// (scheduler_step_counter::spin_found_work, woken_up and
    /// sentinel_found_work); an idle period that ended in step i lasted about
    /// 2^i - 1 to 2^(i+1) - 1 microseconds. Every update period the tuner adds
    /// the new counts of each worker to its halved earlier ones (halved by a
    /// shift, so that counts of 1 drop out), and spins for the number of steps
    /// whose expected cost is the lowest (see timeline_cost): a period that
    /// ends within the spin costs its length, one that ends later costs the
    /// whole spin and a wake cost for each timed wait it went through, one per
    /// step after the spin (without a spin the worker sleeps through a single
    /// period, rule 7 of scheduling_policy). In fast idle mode the empty rounds
    /// of the scheduling loop before each step are part of the cost too: they
    /// last about as long as the step times a scale
    /// (hpx.idle_backoff_rounds_scale), and periods that end in them are
    /// counted as well (rounds_found_work), so the tuner can choose the scale
    /// together with the spin
    /// (hpx.scheduler_tuner.adaptive-spin.tune_rounds_scale, off by default: a
    /// scale saves idle CPU time on mostly idle pools, but its shorter rounds
    /// send idle workers through the backoff steps, where they steal more and
    /// sleep, which costs busy fine-grained programs with many workers). It
    /// changes the spin time of a worker only once it has seen enough periods
    /// (min_periods) and only if the new number of steps is cheaper by more
    /// than a twentieth.
    ///
    /// With a maximum age (max_age greater than 0), the earlier counts of a
    /// worker are halved when the worker has min_periods new idle periods
    /// instead of at every update: each decision rests on at least that many
    /// new periods, whatever the update period, so a worker with many idle
    /// periods decides at every update and one with few after as many
    /// updates as it needs to collect them. A worker that hasn't collected
    /// them within max_age has its counts halved without a decision, so
    /// that old periods don't decide for it.
    ///
    /// With hpx.scheduler_tuner.adaptive-spin.tune_sentinel (off by default)
    /// the tuner also decides whether the pool has a sentinel at all
    /// (hpx.scheduler_policy.idle_sentinel): it weighs the time the sentinel
    /// spun (sentinel_spun) against the wake ups its finds saved
    /// (sentinel_found_work), turns the sentinel off after
    /// sentinel_drop_after updates in a row in which it didn't pay, and
    /// turns it on again for one update every sentinel_probe_every updates
    /// to see whether it pays by then.
    ///
    /// The tuner neither reads a clock nor changes anything on the hot path:
    /// the counts come from the scheduler, the lengths of the steps are their
    /// nominal ones. Only a worker without a spin, which sleeps through a
    /// single long period, has the scheduler read the clock when that period
    /// ends, to count it in the step it would have ended in otherwise.
    ///
    /// A worker takes each backoff step only after empty rounds of its
    /// scheduling loop. In normal mode these are hpx.max_idle_loop_count
    /// rounds, not tied to the steps and not part of the model: they are
    /// spent the same way whatever the spin, and with many of them idle
    /// periods end after few steps, so the tuner keeps spinning. In fast idle
    /// mode the rounds before step i last about as long as the step times
    /// hpx.idle_backoff_rounds_scale (see
    /// scheduler_base::idle_round_limit), and the tuner chooses the scale if
    /// it is to (tune_rounds_scale).
    /// The thresholds of stealing derived from hpx.max_idle_loop_count go by
    /// the backoff there: a worker passes them once it takes its first step
    /// (see scheduler_base::idle_loop_progress), sooner with a smaller scale.
    ///
    /// The source file (adaptive_spin_tuner.cpp) describes how the tuner
    /// works in detail: the timeline of an idle worker it assumes, what it
    /// counts, how it ages the counts, its cost model and how it decides.
    ///
    /// Spinning before blocking for about as long as blocking costs is the
    /// competitive rule of the spin-then-block literature, and choosing the
    /// spin from the waiting times seen so far is its adaptive form:
    ///
    /// - A. R. Karlin, K. Li, M. S. Manasse, S. Owicki, "Empirical studies of
    ///   competitive spinning for a shared-memory multiprocessor", Proceedings
    ///   of the 13th ACM Symposium on Operating Systems Principles (SOSP),
    ///   1991, pp. 41-55, doi:10.1145/121133.286599.
    /// - B.-H. Lim, A. Agarwal, "Waiting algorithms for synchronization in
    ///   large-scale multiprocessors", ACM Transactions on Computer Systems
    ///   11(3), 1993, pp. 253-294.
    ///
    /// Counting the idle periods in bins of the backoff steps instead of timing
    /// them follows the "teo" (timer events oriented) idle governor of Linux,
    /// which keeps counts of idle durations in bins aligned with the target
    /// residencies of the idle states (see "CPU Idle Time Management" in the
    /// Linux kernel's admin guide).
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT adaptive_spin_tuner
      : public scheduler_tuner_part
    {
    public:
        /// The idle periods a worker needs to have been seen (after the
        /// halving of the earlier ones) before its spin time is changed.
        static constexpr std::uint32_t min_periods = 16;

        /// The longest spin, in backoff steps (about a millisecond).
        static constexpr std::uint32_t max_spin_steps =
            scheduler_tuning_counters::steps - 1;

        /// The updates in a row in which the sentinel didn't pay after which
        /// the tuner turns it off (tune_sentinel).
        static constexpr std::uint32_t sentinel_drop_after = 4;

        /// The updates after which the tuner turns a sentinel it turned off
        /// on again for one update, to see whether it pays (tune_sentinel).
        static constexpr std::uint32_t sentinel_probe_every = 16;

        /// The price of a microsecond of spinning against one of a wake up
        /// without hpx.scheduler_tuner.adaptive-spin.spin_weight
        /// (HPX_SCHEDULER_TUNER_SPIN_WEIGHT_DEFAULT).
        static constexpr float default_spin_weight =
            static_cast<float>(HPX_SCHEDULER_TUNER_SPIN_WEIGHT_DEFAULT);

        /// wake_cost is the cost of waking up a sleeping worker in
        /// microseconds; 0 takes the spin time each worker was configured
        /// with (hpx.min_idle_backoff_time), which is meant to be about as
        /// long as a sleep takes at least. spin_weight weighs a microsecond
        /// of spinning against one of waking up (1: the same; by default
        /// default_spin_weight, see adaptive_spin_tuner.cpp). max_age is
        /// the longest time a worker collects new idle periods before its
        /// counts are halved (0: they are halved at every update).
        /// tune_rounds_scale lets the tuner choose
        /// hpx.idle_backoff_rounds_scale in fast idle mode as well; without
        /// it (the default) the tuner leaves the scale as configured (0:
        /// the count of rounds before every step of the schedulers without
        /// a tuner) and chooses the spin only. tune_sentinel lets the tuner
        /// turn the pool's sentinel off and on
        /// (hpx.scheduler_policy.idle_sentinel); without it (the default)
        /// the tuner leaves the sentinel as configured.
        adaptive_spin_tuner(std::chrono::milliseconds period,
            float wake_cost = 0.0f, float spin_weight = default_spin_weight,
            std::chrono::milliseconds max_age = std::chrono::milliseconds(0),
            bool tune_rounds_scale = false, bool tune_sentinel = false);

        [[nodiscard]] std::string_view name() const noexcept override
        {
            return "adaptive-spin";
        }

        /// hpx.min_idle_backoff_time, hpx.idle_backoff_rounds_scale if the
        /// part chooses the scale too (tune_rounds_scale), and
        /// hpx.scheduler_policy.idle_sentinel if it chooses the sentinel
        /// (tune_sentinel).
        [[nodiscard]] std::span<std::string_view const> settings()
            const noexcept override;

        void attach(scheduler_tuning_parameters& parameters) override;

        /// The given period, or none if the scheduler has no
        /// hpx.min_idle_backoff_time to tune.
        [[nodiscard]] std::chrono::milliseconds period() const override;

        void update(scheduler_tuning_counters const& counters,
            scheduler_tuning_parameters& parameters) override;

        /// The expected cost of spinning for the given number of backoff
        /// steps, for idle periods as given: periods[n - 1] is the number of
        /// periods that ended after n steps, in step n - 1 (the counts of
        /// spin_found_work, woken_up and sentinel_found_work for that
        /// step), the last element
        /// those that ended later. A period of n steps lasted about
        /// 1.5 * 2^(n-1) - 1 microseconds; it costs spin_weight times that
        /// if it ended within the spin, and spin_weight times the spin
        /// (2^steps - 1 microseconds) plus wake_cost for each of the
        /// n - steps timed waits of the steps after the spin if it didn't:
        /// each of those steps is a sleep of its own, all but the last ran
        /// out. Without a spin (steps 0) the worker sleeps through one long
        /// period instead, which costs a single wake_cost.
        [[nodiscard]] static double spin_cost(
            std::span<std::uint32_t const> periods, std::uint32_t steps,
            float wake_cost, float spin_weight) noexcept;

        /// The number of backoff steps, at most max_steps, whose spin_cost is
        /// the lowest; the smallest of several equal ones.
        [[nodiscard]] static std::uint32_t cheapest_spin_steps(
            std::span<std::uint32_t const> periods, float wake_cost,
            float spin_weight,
            std::uint32_t max_steps = max_spin_steps) noexcept;

        /// The scales of the empty rounds of the scheduling loop before a
        /// backoff step (hpx.idle_backoff_rounds_scale) the tuner chooses
        /// from in fast idle mode.
        static constexpr std::array<float, 7> rounds_scales = {
            {0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f}};

        /// The expected cost of an idle period that ends after end_us
        /// microseconds, with the given spin (in steps) and rounds scale. A
        /// worker runs empty rounds of its scheduling loop before every
        /// backoff step i, for about scale times p_i = 2^i microseconds (at
        /// most max_period), awake; then it spins through step i if i is
        /// less than steps, awake, or sleeps through it, which costs a wake
        /// up whether a notification or the end of the step ends it.
        /// Without a spin (steps 0) each sleep lasts max_period. A scale of
        /// 0 leaves the rounds out (normal mode, where they aren't tied to
        /// the steps). With a cap (cap_us greater than 0,
        /// hpx.fast_idle_cap_time) the rounds before a step last at most
        /// that long. The cost is spin_weight per microsecond awake plus
        /// wake_cost per wake up.
        [[nodiscard]] static double timeline_cost(double end_us,
            std::uint32_t steps, float scale, double max_period,
            float wake_cost, float spin_weight, double cap_us = 0.0) noexcept;

        /// When an idle period counted in the given step ended, taken as the
        /// middle of where it ended with the given spin (steps) and rounds
        /// scale: in the rounds before the step (in_rounds) or in the step.
        /// The steps are those of the ladder (1, 2, 4 ... us). A worker
        /// without a spin (steps 0) runs only the rounds before step 0 and
        /// then sleeps; its periods are counted by the time it slept, on
        /// the ladder without rounds, and are placed so. cap_us as for
        /// timeline_cost.
        [[nodiscard]] static double end_of_period(std::uint32_t step,
            bool in_rounds, std::uint32_t steps, float scale, double max_period,
            double cap_us = 0.0) noexcept;

        /// The cost of the idle periods counted with the spin and rounds
        /// scale current_steps and current_scale (in_steps[i] ended in step
        /// i, in_rounds[i] in the rounds before it; the last elements also
        /// count all later ones), if the worker had spun for steps steps with
        /// rounds of the given scale instead (see timeline_cost; cap_us as
        /// there).
        [[nodiscard]] static double settings_cost(
            std::span<std::uint32_t const> in_steps,
            std::span<std::uint32_t const> in_rounds,
            std::uint32_t current_steps, float current_scale,
            std::uint32_t steps, float scale, double max_period,
            float wake_cost, float spin_weight, double cap_us = 0.0) noexcept;

        /// The price of a wake up of the given worker in the cost model, in
        /// microseconds: hpx.scheduler_tuner.adaptive-spin.wake_cost, or
        /// without it the worker's configured spin time (fixed in attach; 0
        /// before).
        [[nodiscard]] float wake_cost(std::size_t const worker) const noexcept
        {
            return worker < worker_wake_cost_.size() ?
                worker_wake_cost_[worker] :
                0.0f;
        }

        /// The number of backoff steps a worker spins for with the given
        /// spin time in microseconds (the steps shorter than it), and the
        /// spin time that spins for the given number of steps.
        [[nodiscard]] static std::uint32_t steps_of_spin_time(
            float spin_time) noexcept;
        [[nodiscard]] static float spin_time_of_steps(
            std::uint32_t steps) noexcept;

    private:
        using periods_type =
            std::array<std::uint32_t, scheduler_tuning_counters::steps>;
        // the readings of spin_found_work, woken_up, sentinel_found_work
        // and rounds_found_work
        using readings_type = std::array<periods_type, 4>;

        // sets the spin time of worker w and, in fast idle mode, the scale of
        // its rounds to the cheapest for the given idle periods (ended in a
        // step, in the rounds before it), if that is cheaper by more than a
        // twentieth; returns whether it changed them
        bool decide_spin(std::size_t w, periods_type const& periods,
            periods_type const& rounds_periods,
            scheduler_tuning_parameters& parameters);

        // turns the sentinel off or on for the cost of its spins and the
        // saving of its finds since the last update (tune_sentinel)
        void decide_sentinel(double cost, double saving,
            scheduler_tuning_parameters& parameters);

        std::chrono::milliseconds const period_;
        float const wake_cost_;
        float const spin_weight_;
        // the updates a worker collects new idle periods for at most (0:
        // the counts are halved at every update)
        std::uint32_t const max_age_updates_;
        // whether the tuner chooses hpx.idle_backoff_rounds_scale too
        bool const tune_rounds_scale_;
        // whether the tuner chooses hpx.scheduler_policy.idle_sentinel too
        bool const tune_sentinel_;
        // whether the sentinel is on for one update to see whether it pays
        // (see decide_sentinel)
        bool sentinel_probing_ = false;
        // the names of the settings the tuner writes (see settings)
        std::array<std::string_view, 3> settings_names_{};
        std::size_t num_settings_ = 0;
        std::size_t spin_time_ = scheduler_tuning_parameters::npos;
        std::size_t max_time_ = scheduler_tuning_parameters::npos;
        std::size_t rounds_scale_ = scheduler_tuning_parameters::npos;
        std::size_t cap_time_ = scheduler_tuning_parameters::npos;
        std::size_t sentinel_ = scheduler_tuning_parameters::npos;
        // the sentinel (tune_sentinel): the updates in a row in which it
        // didn't pay, and the updates since it was turned off
        std::uint32_t sentinel_losses_ = 0;
        std::uint32_t sentinel_off_updates_ = 0;
        // per worker: the wake cost, the idle periods seen (decayed), the
        // counters at the last update, and the new idle periods and updates
        // since the counts were last halved
        std::vector<float> worker_wake_cost_;
        std::vector<periods_type> periods_;
        std::vector<periods_type> rounds_periods_;
        std::vector<readings_type> last_;
        // per worker: the readings of sentinel_spun at the last update
        std::vector<periods_type> last_spun_;
        std::vector<std::uint64_t> fresh_;
        std::vector<std::uint32_t> age_;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
