//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/threading_base/scheduler_tuning.hpp>
#include <hpx/threading_base/scheduler_tuning_counters.hpp>
#include <hpx/threading_base/tuners/adaptive_spin_tuner.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

// How adaptive-spin works
// =======================
//
// The tuner chooses, for every worker of a pool, how long the worker spins
// before it sleeps when it runs out of work (hpx.min_idle_backoff_time) and,
// in fast idle mode, how many empty rounds of its scheduling loop it runs
// before each step of its backoff (hpx.idle_backoff_rounds_scale). It does
// so from where the idle periods of the worker ended, as counted by the
// scheduler, with a model of what an idle period costs. It reads no clock.
//
// 1. The timeline of an idle worker
// ---------------------------------
//
// A worker that finds no work goes through the steps of its backoff, step
// 0, 1, 2, ..., each with a nominal period p_i = 2^i microseconds, at most
// hpx.max_idle_backoff_time (M below, 1000 us by default). Before each step
// it runs empty rounds of its scheduling loop (it looks at its own queues
// and tries to steal from every victim):
//
//     rounds(0) step(0) rounds(1) step(1) rounds(2) step(2) ...
//
// - The rounds: in normal mode hpx.max_idle_loop_count of them (200000 by
//   default) before every step; they are not tied to the steps, and the
//   model leaves them out. In fast idle mode they last about scale * p_i,
//   at most the cap (hpx.fast_idle_cap_time, if set): the scheduling loop
//   measures the rate of the worker's rounds over each run of them between
//   two steps, and the scheduler turns that time into a number of rounds
//   (scheduler_base::idle_round_limit). The worker is awake throughout.
//   A round in which the worker converted staged threads doesn't count
//   towards the step (the work shows up in the next round).
// - The thresholds derived from hpx.max_idle_loop_count count the rounds
//   in normal mode (hpx.thread_queue.idle_loop_count_steal_staged, after
//   which a worker steals staged threads, and half of
//   hpx.max_idle_loop_count, after which the work-requesting schedulers
//   lift their early stealing minimum). In fast idle mode, where the rounds
//   before the first steps are only a few, they go by the backoff instead
//   (scheduler_base::idle_loop_progress): until the worker takes its first
//   step each round counts as 1 + hpx.max_idle_loop_count / 1024 of them,
//   as fast idle mode used to count every round, and once it has backed off
//   it is past all of them.
// - The step: a step shorter than the spin time is spun through (awake,
//   it leaves the spin as soon as it sees work); the others are slept
//   through, each a timed wait of its own that ends when its period runs
//   out or when a notification for new work wakes the worker. Without a
//   spin (a spin time of 1 us or less) the worker sleeps for M at once in
//   each step instead of through the short periods (rule 7 of
//   scheduling_policy). One worker that would sleep spins through the
//   period instead (the sentinel); for the model it is a sleeping worker
//   that was woken up.
//
// The spin is expressed in steps: a spin time t spins through the steps
// whose period is shorter than t (steps_of_spin_time), so 50 us spins
// through steps 0 to 5 (1 + 2 + ... + 32 = 63 us). The tuner sets the spin
// time of s steps as 2^s us (spin_time_of_steps), so 0 steps is 1 us, no
// spin.
//
// An idle period ends when the worker gets work. Where on the timeline that
// happens is what the scheduler counts, per worker and per step i
// (scheduler_tuning_counters, the step counters):
//
// - spin_found_work: in the spin through step i,
// - woken_up: a notification woke the worker sleeping in step i,
// - sentinel_found_work: the sentinel found work spinning through step i,
// - rounds_found_work: in the rounds before step i (fast idle mode only;
//   the scheduling loop reports how many empty rounds it ran when it got
//   work, see local_priority_queue_scheduler::on_found_work).
//
// The first three are "ended in step i", the last "ended in the rounds
// before step i". A worker without a spin has its periods counted in the
// step they would have ended in on the ladder of 1, 2, 4 ... us
// (scheduling_policy::step_of_idle_time, from the time it slept), so the
// counts mean the same whatever the spin. The last step (10, about a
// millisecond) also counts all longer periods. Periods that end by a timed
// wait running out aren't counted: the worker goes on to the next step.
//
// 2. Collecting the counts (update)
// ---------------------------------
//
// The tuner's update runs every update period (hpx.scheduler_tuner.period,
// 20 ms by default), on a worker of the pool or on a thread of its own,
// never on the path of a worker looking for work. For every worker it
// reads the four step counters, takes the difference to the values it read
// last time (the counters wrap around, their difference doesn't), and adds
// the new periods to what it holds for the worker: periods_[w] (ended in a
// step) and rounds_periods_[w] (ended in the rounds before it).
//
// What it holds decays, so that old periods matter less:
//
// - without a maximum age (max_age 0) the held counts are halved at every
//   update before the new ones are added, and the worker decides as soon
//   as it holds min_periods (16) periods in all. A worker with few idle
//   periods per update never gets there: about 8 per update are needed.
// - with a maximum age (hpx.scheduler_tuner.max_age) the counts are kept
//   until the worker has min_periods new periods (fresh_), and it decides
//   then and halves them; a worker that doesn't collect them within max_age
//   (age_, in updates) has its counts halved without a decision, so that
//   periods older than that don't decide for it. Each decision rests on at
//   least min_periods new periods, whatever the update period.
//
// Halving is a shift, so a count of 1 drops out.
//
// 3. The cost of an idle period (timeline_cost)
// ---------------------------------------------
//
// For a period that ends after T microseconds, and a candidate setting of s
// spin steps and rounds scale x, the tuner walks the timeline above until T:
//
// - time in the rounds and in spun steps is awake time,
// - every step slept in costs one wake up (the timed out ones and the one
//   that ends the period alike).
//
// The cost is spin_weight * awake time + wake_cost * wake ups:
//
// - wake_cost (hpx.scheduler_tuner.wake_cost, us) is what waking a sleeping
//   worker costs; 0 takes each worker's configured spin time, which is meant
//   to be about as long as a sleep lasts at least (50 us: Linux's timer
//   slack).
// - spin_weight (hpx.scheduler_tuner.spin_weight) weighs a microsecond awake
//   against one of a wake up (1: the same).
//
// A short period is cheapest awake (cost T < wake_cost); a long one is
// cheapest asleep early (a few microseconds of rounds and one wake up). The
// steps after the spin are each a timed wait, so a short spin followed by
// many slept steps is the worst of both: the model charges each of them.
// With scale 0 (no rounds) this is spin_cost: a period ending in step n-1
// costs 1.5 * 2^(n-1) - 1 us if it ended within the spin, and the whole spin
// plus a wake up for each of the n - s steps slept in otherwise.
//
// 4. From counts to times (end_of_period, settings_cost)
// -------------------------------------------------------
//
// The counts say in which phase a period ended, not when. The tuner takes
// the middle of that phase on the timeline of the setting the counts were
// collected with (the current one): a period counted in the rounds before
// step i ended after
//
//     sum_{j<i} (x + 1) * p_j + x * p_i / 2
//
// microseconds, one counted in step i after sum_{j<i} (x + 1) * p_j +
// x * p_i + p_i / 2. These are the ladder's steps whatever the spin (see
// above). The cost of a candidate setting for all the periods of a worker
// is the sum over the phases of the count times the timeline cost of that
// end time with the candidate (settings_cost).
//
// The end times come from the nominal lengths. A round of the loop lasts
// longer than measured when many workers are awake (they write what it
// reads), so the real timeline is longer than the model's; the counts still
// say which phase a period ended in, which is what the decision rests on.
//
// 5. The decision (decide_spin)
// -----------------------------
//
// For a worker that holds enough periods:
//
// - current: the spin steps of its spin time and, in fast idle mode, its
//   rounds scale. Fast idle mode is recognized by periods having ended in
//   the rounds (rounds_found_work); without any, the rounds are left out
//   (scale 0 in the model) and the scale isn't changed.
// - candidates: every spin of 0 to 10 steps, with every scale of
//   rounds_scales (0.125 to 8) in fast idle mode, or the current scale
//   otherwise. The scales are tried from the smallest up and a candidate
//   wins only if it is cheaper, so of several that cost the same the one
//   with the fewest rounds wins: the model charges a round like a spin of
//   the same length, but rounds read the queues of every victim and slow
//   down the other workers.
// - the cheapest candidate replaces the current setting only if it is
//   cheaper by more than a twentieth (best_cost < 0.95 * current_cost), so
//   that noise doesn't make the settings flip.
//
// The settings are written per worker (scheduler_tuning_parameters). The
// scheduler reads the spin time at every step and the scale when the
// worker next takes a step (it rebuilds its round limits when the scale
// changed), so a decision applies to the next idle period.
//
// 6. What the tuner doesn't see
// -----------------------------
//
// - How long a timed wait really lasts: a sleep costs wake_cost, whatever
//   the system (a millisecond or more on Windows).
// - What a worker awake costs the others: the rounds and the sentinel read
//   lines that sleeping workers don't, which slows down everybody's
//   rounds. Only the tie-break above leans against it.
// - Periods longer than about two milliseconds: they all count in the
//   last step.
// - Work found in the steps before the scheduler counts: a worker that
//   finds work before it took a step at all (in the rounds before step 0
//   in normal mode) isn't counted.
// - That the scale moves the thresholds of stealing: with a smaller scale a
//   worker takes its first step, and so passes the thresholds derived from
//   hpx.max_idle_loop_count (see the timeline above), sooner. The model
//   only weighs being awake against waking up, not whom the worker steals
//   from.

namespace hpx::threads::policies {

    namespace {
        // the updates within max_age, at least one (0: none)
        std::uint32_t updates_within(std::chrono::milliseconds const max_age,
            std::chrono::milliseconds const period) noexcept
        {
            if (max_age.count() <= 0 || period.count() <= 0)
                return 0;
            return static_cast<std::uint32_t>(
                (std::max) (max_age.count() / period.count(), std::int64_t(1)));
        }
    }    // namespace

    adaptive_spin_tuner::adaptive_spin_tuner(
        std::chrono::milliseconds const period, float const wake_cost,
        float const spin_weight, std::chrono::milliseconds const max_age)
      : period_(period)
      , wake_cost_(wake_cost)
      , spin_weight_(spin_weight)
      , max_age_updates_(updates_within(max_age, period))
    {
        HPX_ASSERT(period.count() > 0 && wake_cost >= 0.0f &&
            spin_weight >= 0.0f && max_age.count() >= 0);
    }

    void adaptive_spin_tuner::attach(scheduler_tuning_parameters& parameters)
    {
        // the setting exists only with HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF;
        // without it there is nothing to tune
        spin_time_ = parameters.find("hpx.min_idle_backoff_time");
        if (spin_time_ == scheduler_tuning_parameters::npos)
            return;

        std::size_t const num_workers = parameters.num_workers();
        worker_wake_cost_.resize(num_workers);
        for (std::size_t w = 0; w != num_workers; ++w)
        {
            // the configured spin time is how long a sleep lasts at least
            worker_wake_cost_[w] = wake_cost_ > 0.0f ?
                wake_cost_ :
                (std::max) (parameters.get<float>(w, spin_time_), 1.0f);
        }
        max_time_ = parameters.find("hpx.max_idle_backoff_time");
        rounds_scale_ = parameters.find("hpx.idle_backoff_rounds_scale");
        // the cap of the rounds before a step (hpx.fast_idle_cap_time, for
        // the whole pool), which the tuner doesn't change: it shortens the
        // rounds the scale would make
        cap_time_ = parameters.find("hpx.fast_idle_cap_time");
        periods_.assign(num_workers, periods_type{});
        rounds_periods_.assign(num_workers, periods_type{});
        last_.assign(num_workers, readings_type{});
        fresh_.assign(num_workers, 0);
        age_.assign(num_workers, 0);
    }

    std::chrono::milliseconds adaptive_spin_tuner::update_period() const
    {
        return spin_time_ == scheduler_tuning_parameters::npos ?
            std::chrono::milliseconds(0) :
            period_;
    }

    double adaptive_spin_tuner::spin_cost(
        std::span<std::uint32_t const> const periods, std::uint32_t const steps,
        float const wake_cost, float const spin_weight) noexcept
    {
        // a spin of steps steps lasts 1 + 2 + ... + 2^(steps-1) us
        double const spin = std::ldexp(1.0, static_cast<int>(steps)) - 1.0;
        double cost = 0.0;
        for (std::size_t i = 0; i != periods.size(); ++i)
        {
            auto const n = static_cast<std::uint32_t>(i + 1);
            if (n <= steps)
            {
                // ended within the spin, after 2^(n-1) - 1 to 2^n - 1 us
                double const length =
                    1.5 * std::ldexp(1.0, static_cast<int>(n - 1)) - 1.0;
                cost += periods[i] * static_cast<double>(spin_weight) * length;
            }
            else
            {
                // a timed wait in each step after the spin, or one long one
                // without a spin
                double const waits =
                    steps == 0 ? 1.0 : static_cast<double>(n - steps);
                cost += periods[i] *
                    (static_cast<double>(spin_weight) * spin +
                        waits * static_cast<double>(wake_cost));
            }
        }
        return cost;
    }

    std::uint32_t adaptive_spin_tuner::cheapest_spin_steps(
        std::span<std::uint32_t const> const periods, float const wake_cost,
        float const spin_weight, std::uint32_t const max_steps) noexcept
    {
        std::uint32_t best = 0;
        double best_cost = spin_cost(periods, 0, wake_cost, spin_weight);
        for (std::uint32_t steps = 1; steps <= max_steps; ++steps)
        {
            double const cost =
                spin_cost(periods, steps, wake_cost, spin_weight);
            if (cost < best_cost)
            {
                best = steps;
                best_cost = cost;
            }
        }
        return best;
    }

    namespace {
        // the nominal period of step i (us), at most max_period
        double step_period(std::uint32_t const i, double const max_period)
        {
            return (std::min) (std::ldexp(1.0,
                                   static_cast<int>(
                                       (std::min) (i, std::uint32_t(30)))),
                max_period);
        }

        // how long the empty rounds before step i last: scale times the
        // step's period, at most the cap (if there is one)
        double rounds_length(std::uint32_t const i, float const scale,
            double const max_period, double const cap_us)
        {
            double const rounds =
                static_cast<double>(scale) * step_period(i, max_period);
            return cap_us > 0.0 ? (std::min) (rounds, cap_us) : rounds;
        }

        // how long the worker spends in step i itself
        double step_length(std::uint32_t const i, std::uint32_t const steps,
            double const max_period)
        {
            return steps == 0 ? max_period : step_period(i, max_period);
        }
    }    // namespace

    double adaptive_spin_tuner::timeline_cost(double const end_us,
        std::uint32_t const steps, float const scale, double const max_period,
        float const wake_cost, float const spin_weight,
        double const cap_us) noexcept
    {
        double awake = 0.0;
        double wakes = 0.0;
        double now = 0.0;
        // the last step repeats; stop at a bound in case the periods are 0
        for (std::uint32_t i = 0; i != 4096; ++i)
        {
            std::uint32_t const step =
                (std::min) (i, static_cast<std::uint32_t>(max_spin_steps));

            // the empty rounds before the step, awake
            double const rounds =
                rounds_length(step, scale, max_period, cap_us);
            if (end_us <= now + rounds)
            {
                awake += end_us - now;
                break;
            }
            awake += rounds;
            now += rounds;

            // the step: spun (awake) or slept (a wake up)
            double const length = step_length(step, steps, max_period);
            if (i < steps)
            {
                if (end_us <= now + length)
                {
                    awake += end_us - now;
                    break;
                }
                awake += length;
            }
            else
            {
                wakes += 1.0;
                if (end_us <= now + length)
                {
                    break;
                }
            }
            now += length;
            if (length <= 0.0 && rounds <= 0.0)
            {
                break;
            }
        }
        return static_cast<double>(spin_weight) * awake +
            static_cast<double>(wake_cost) * wakes;
    }

    double adaptive_spin_tuner::end_of_period(std::uint32_t const step,
        bool const in_rounds, [[maybe_unused]] std::uint32_t const steps,
        float const scale, double const max_period,
        double const cap_us) noexcept
    {
        // The steps are those of the ladder whatever the spin: a worker
        // without a spin, which sleeps for max_period at once, has its
        // periods counted in the step they would have ended in on the ladder
        // (scheduling_policy::step_of_idle_time).
        double start = 0.0;
        for (std::uint32_t i = 0; i != step; ++i)
        {
            start += rounds_length(i, scale, max_period, cap_us) +
                step_period(i, max_period);
        }
        double const period = step_period(step, max_period);
        double const rounds = rounds_length(step, scale, max_period, cap_us);
        return in_rounds ? start + rounds / 2 : start + rounds + period / 2;
    }

    double adaptive_spin_tuner::settings_cost(
        std::span<std::uint32_t const> const in_steps,
        std::span<std::uint32_t const> const in_rounds,
        std::uint32_t const current_steps, float const current_scale,
        std::uint32_t const steps, float const scale, double const max_period,
        float const wake_cost, float const spin_weight,
        double const cap_us) noexcept
    {
        double cost = 0.0;
        auto const add = [&](std::span<std::uint32_t const> const periods,
                             bool const in_rounds_) {
            for (std::size_t i = 0; i != periods.size(); ++i)
            {
                if (periods[i] == 0)
                    continue;
                double const end = end_of_period(static_cast<std::uint32_t>(i),
                    in_rounds_, current_steps, current_scale, max_period,
                    cap_us);
                cost += periods[i] *
                    timeline_cost(end, steps, scale, max_period, wake_cost,
                        spin_weight, cap_us);
            }
        };
        add(in_steps, false);
        add(in_rounds, true);
        return cost;
    }

    std::uint32_t adaptive_spin_tuner::steps_of_spin_time(
        float const spin_time) noexcept
    {
        // step i lasts 2^i us and is spun if that is shorter than spin_time
        std::uint32_t steps = 0;
        while (steps < 31 &&
            std::ldexp(1.0, static_cast<int>(steps)) <
                static_cast<double>(spin_time))
        {
            ++steps;
        }
        return steps;
    }

    float adaptive_spin_tuner::spin_time_of_steps(
        std::uint32_t const steps) noexcept
    {
        // the steps before the first one of 2^steps us
        return static_cast<float>(std::ldexp(1.0, static_cast<int>(steps)));
    }

    void adaptive_spin_tuner::update(scheduler_tuning_counters const& counters,
        scheduler_tuning_parameters& parameters)
    {
        if (spin_time_ == scheduler_tuning_parameters::npos)
            return;

        std::size_t const num_workers =
            (std::min) (parameters.num_workers(), counters.num_workers());
        for (std::size_t w = 0; w != num_workers; ++w)
        {
            // The periods that ended in each step since the last update: a
            // spin through the step found work, a notification woke up the
            // worker sleeping through it, or the worker spun through it as
            // the sentinel and found work (as a sleeping worker would have
            // been woken up). Added to the earlier ones, which are halved at
            // every update, or with a maximum age once the worker has
            // min_periods new ones or max_age has passed (below); the
            // counters wrap around, their difference doesn't.
            auto& periods = periods_[w];
            auto& rounds_periods = rounds_periods_[w];
            auto& last = last_[w];
            bool const halve_now = max_age_updates_ == 0;
            std::uint64_t seen = 0;
            std::uint64_t added = 0;
            for (std::size_t i = 0; i != scheduler_tuning_counters::steps; ++i)
            {
                std::uint32_t const found = counters.get_step(
                    w, scheduler_step_counter::spin_found_work, i);
                std::uint32_t const woken =
                    counters.get_step(w, scheduler_step_counter::woken_up, i);
                std::uint32_t const sentinel = counters.get_step(
                    w, scheduler_step_counter::sentinel_found_work, i);
                std::uint32_t const in_rounds = counters.get_step(
                    w, scheduler_step_counter::rounds_found_work, i);
                std::uint32_t const fresh =
                    static_cast<std::uint32_t>(found - last[0][i]) +
                    static_cast<std::uint32_t>(woken - last[1][i]) +
                    static_cast<std::uint32_t>(sentinel - last[2][i]);
                std::uint32_t const fresh_rounds =
                    static_cast<std::uint32_t>(in_rounds - last[3][i]);
                periods[i] = (halve_now ? periods[i] >> 1 : periods[i]) + fresh;
                rounds_periods[i] =
                    (halve_now ? rounds_periods[i] >> 1 : rounds_periods[i]) +
                    fresh_rounds;
                last[0][i] = found;
                last[1][i] = woken;
                last[2][i] = sentinel;
                last[3][i] = in_rounds;
                seen += periods[i] + rounds_periods[i];
                added += fresh + fresh_rounds;
            }

            if (halve_now)
            {
                if (seen >= min_periods)
                    decide_spin(w, periods, rounds_periods, parameters);
                continue;
            }

            // with a maximum age: decide once min_periods new periods were
            // collected, then halve; halve without a decision once max_age
            // has passed
            fresh_[w] += added;
            ++age_[w];
            bool const decide = fresh_[w] >= min_periods;
            if (decide)
                decide_spin(w, periods, rounds_periods, parameters);
            if (decide || age_[w] >= max_age_updates_)
            {
                for (auto& p : periods)
                    p >>= 1;
                for (auto& p : rounds_periods)
                    p >>= 1;
                fresh_[w] = 0;
                age_[w] = 0;
            }
        }
    }

    void adaptive_spin_tuner::decide_spin(std::size_t const w,
        periods_type const& periods, periods_type const& rounds_periods,
        scheduler_tuning_parameters& parameters)
    {
        std::uint32_t const current =
            (std::min) (steps_of_spin_time(
                            parameters.get<float>(w, spin_time_)),
                max_spin_steps);
        double const max_period =
            max_time_ != scheduler_tuning_parameters::npos ?
            static_cast<double>(parameters.get<float>(w, max_time_)) :
            1000.0;

        // The rounds before the steps count only where periods end in them
        // (fast idle mode, see rounds_found_work); otherwise they are not
        // tied to the steps and are left out, and the scale stays.
        bool rounds_seen = false;
        for (std::uint32_t const n : rounds_periods)
        {
            rounds_seen = rounds_seen || n != 0;
        }
        rounds_seen =
            rounds_seen && rounds_scale_ != scheduler_tuning_parameters::npos;
        float const current_scale =
            rounds_seen ? parameters.get<float>(w, rounds_scale_) : 0.0f;

        double const cap_us = cap_time_ != scheduler_tuning_parameters::npos ?
            static_cast<double>(parameters.get<float>(cap_time_)) :
            0.0;

        float const wake_cost = worker_wake_cost_[w];
        auto const cost = [&](std::uint32_t const steps, float const scale) {
            return settings_cost(periods, rounds_periods, current,
                current_scale, steps, scale, max_period, wake_cost,
                spin_weight_, cap_us);
        };

        double const current_cost = cost(current, current_scale);
        std::uint32_t best_steps = current;
        float best_scale = current_scale;
        double best_cost = current_cost;
        // The rounds cost as much in the model as a spin of the same length,
        // but they look at the queues of every victim and so slow down the
        // other workers (more so the more of them are awake): of several
        // settings that cost the same, the one with the smallest scale wins,
        // so the scales are tried from the smallest up.
        auto const try_steps = [&](float const scale) {
            for (std::uint32_t steps = 0; steps <= max_spin_steps; ++steps)
            {
                double const c = cost(steps, scale);
                if (c < best_cost)
                {
                    best_steps = steps;
                    best_scale = scale;
                    best_cost = c;
                }
            }
        };
        if (rounds_seen)
        {
            for (float const scale : rounds_scales)
            {
                try_steps(scale);
            }
        }
        else
        {
            try_steps(current_scale);
        }

        // move only for a clear gain, so that noise doesn't make the
        // settings flip between two values
        if (best_cost >= 0.95 * current_cost)
            return;
        if (best_steps != current)
        {
            parameters.set<float>(
                w, spin_time_, spin_time_of_steps(best_steps));
        }
        if (rounds_seen && best_scale != current_scale)
        {
            parameters.set<float>(w, rounds_scale_, best_scale);
        }
    }
}    // namespace hpx::threads::policies
