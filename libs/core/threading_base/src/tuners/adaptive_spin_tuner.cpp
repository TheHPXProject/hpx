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
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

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
// The decisions
// -------------
//
// At every update, for every worker on its own, the tuner decides:
//
// a. Whether the worker has seen enough idle periods to decide on
//    (min_periods of them, sections 2 and 5); if not, it keeps its
//    settings and collects more.
// b. Which counts are too old to count: halving all of them at every
//    update, or, with a maximum age, after each decision and after
//    max_age without one (section 2).
// c. Whether the worker is in fast idle mode, so that the rounds before
//    the steps are part of the model and their scale is tuned: only if
//    some of its idle periods ended in the rounds (rounds_found_work,
//    section 5). Otherwise the rounds are left out and the scale stays.
// d. How long the worker spins (hpx.min_idle_backoff_time): 0 to 10
//    backoff steps, set as a spin time of 2^steps us. 0 steps (1 us) is
//    no spin, and that changes how the worker sleeps too: it sleeps for
//    hpx.max_idle_backoff_time at once instead of through the short steps
//    (rule 7 of scheduling_policy, section 1).
// e. In fast idle mode, how long the rounds before each step last
//    (hpx.idle_backoff_rounds_scale): one of rounds_scales, 0.125 to 8
//    times the step's period. Chosen together with d, as one setting.
//    It also moves the thresholds of stealing (section 6). A worker
//    without a scale (0, the default, the old count of rounds before every
//    step) starts at 1 when the tuner is attached.
// f. Which of several equally cheap settings wins: the current one, then
//    the one with the smallest scale, then the shortest spin (section 5).
// g. Whether to change anything at all: only if the cheapest setting
//    costs less than 95% of the current one (section 5).
//
// With hpx.scheduler_tuner.adaptive-spin.tune_sentinel it also decides, at
// every update and for the pool as a whole:
//
// h. Whether the pool has a sentinel (hpx.scheduler_policy.idle_sentinel):
//    off once it didn't pay for sentinel_drop_after updates in a row, on
//    again for one update every sentinel_probe_every updates to see whether
//    it pays by then (section 7).
//
// It decides nothing else: the longest step (hpx.max_idle_backoff_time),
// the wake rules, the stealing and, without tune_sentinel, the sentinel keep
// their configured values; the wake cost of each worker is fixed when the
// tuner is attached.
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
// - sentinel_found_work: the sentinel found work spinning through step i
//   (or, if it polls background work instead of spinning, after an idle time
//   that ends in step i; the periods it stayed awake through are counted in
//   sentinel_spun as they complete),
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
// 100 ms by default), on a worker of the pool in a round of its scheduling
// loop (a polling function, see scheduler_base::add_polling_function), not
// while all workers sleep. For every worker it reads the four step
// counters, takes the difference to the values it read last time (the
// counters wrap around, their difference doesn't), and adds
// the new periods to what it holds for the worker: periods_[w] (ended in a
// step) and rounds_periods_[w] (ended in the rounds before it).
//
// What it holds decays, so that old periods matter less:
//
// - without a maximum age (max_age 0) the held counts are halved at every
//   update before the new ones are added, and the worker decides as soon
//   as it holds min_periods (16) periods in all. A worker with few idle
//   periods per update never gets there: about 8 per update are needed.
// - with a maximum age (hpx.scheduler_tuner.adaptive-spin.max_age) the counts
//   are kept until the worker has min_periods new periods (fresh_), and it
//   decides then and halves them; a worker that doesn't collect them within
//   max_age (age_, in updates) has its counts halved without a decision, so
//   that periods older than that don't decide for it. Each decision rests on at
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
// - wake_cost (hpx.scheduler_tuner.adaptive-spin.wake_cost, us) is what
//   waking a sleeping worker costs; 0 takes each worker's configured spin
//   time, which is meant to be about as long as a sleep lasts at least (50 us:
//   Linux's timer slack).
// - spin_weight (hpx.scheduler_tuner.adaptive-spin.spin_weight) weighs a
//   microsecond awake against one of a wake up (1: the same; by default 0.25,
//   HPX_SCHEDULER_TUNER_SPIN_WEIGHT_DEFAULT). A busy core loses little to its
//   neighbours spinning (hpx_tune measures a few percent), so a microsecond
//   spun costs less than one spent waking a worker up. The default matters most
//   where nothing measured it: at 1, a spin longer than the wake cost never
//   pays, so a worker whose periods end late once it sleeps at once (they end
//   late because it sleeps: the work it would have caught goes to the others
//   meanwhile) keeps sleeping at once, and where every idle period is on the
//   path of the program that made it several times slower; at 0.25 a spin of up
//   to four times the wake cost pays, and such a worker spins again.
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
// x * p_i + p_i / 2. A worker without a spin runs only the rounds before
// step 0 and then sleeps, and its periods are counted by the time it slept,
// on the ladder without rounds (see above); one of its periods counted in
// step i ended after x * p_0 + sum_{j<i} p_j + p_i / 2. Placed on the
// timeline with the rounds of every earlier step, as a spinning worker's,
// it would look several times longer than it was (a sleep of 32 to 63 us,
// step 6, at about 840 us with scale 8), and sleeping at once would look
// right for periods that a spin would have ended. The cost of a candidate
// setting for all the periods of a worker is the sum over the phases of the
// count times the timeline cost of that end time with the candidate
// (settings_cost).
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
//
// 7. The sentinel (tune_sentinel)
// -------------------------------
//
// One idle worker of the pool that would sleep spins through its period
// instead, if no other one does (the sentinel, rule 9 of scheduling_policy).
// It finds new work within a round instead of after a wake up, but it keeps
// a core busy while the pool is idle: with several processes on a node, one
// core per process while the programs wait. With
// hpx.scheduler_tuner.adaptive-spin.tune_sentinel the tuner weighs the two
// at every update, for the pool, from the new counts since the last update
// summed over the workers:
//
// - cost = spin_weight * sum_i spun_i * p_i, spun_i the periods spun
//   through as the sentinel in step i (sentinel_spun), p_i the step's
//   nominal period (2^i us, at most the worker's hpx.max_idle_backoff_time;
//   for the last step, which also counts all later ones, that maximum): the
//   time the sentinel was awake, whether or not it found work;
// - saving = sum_i found_i * wake_cost, found_i the periods in which the
//   sentinel found work in step i (sentinel_found_work), each a wake up a
//   sleeping worker would have needed; wake_cost is that of the worker that
//   was the sentinel.
//
// The sentinel pays in an update if saving >= 0.95 * cost (an update without
// a sentinel's spin costs nothing and pays). The tuner keeps a small state
// machine (decide_sentinel):
//
// a. On: the sentinel is turned off (hpx.scheduler_policy.idle_sentinel 0)
//    once it didn't pay in sentinel_drop_after (4) updates in a row; any
//    update in which it paid starts the count again.
// b. Off: every sentinel_probe_every (16) updates the sentinel is turned on
//    for one update (a probe); idle workers go on to sleep otherwise.
// c. The update after a probe decides from the probe's update alone: if the
//    sentinel paid, it stays on (a), otherwise it is turned off again (b).
//
// The cost and the saving use the nominal periods, as the rest of the
// model does. What the sentinel's core costs the other processes on the node
// is not seen: spin_weight stands for it. Without tune_sentinel, or if the
// pool's scheduler has no hpx.scheduler_policy.idle_sentinel, the tuner
// leaves the sentinel alone.

namespace hpx::threads::policies {

    namespace {
        // the updates within max_age, at least one (0: none); a max_age of
        // 100 ms with updates every 20 ms is 5 updates, one of 10 ms (less
        // than an update period) is 1: every update decides or halves
        std::uint32_t updates_within(std::chrono::milliseconds const max_age,
            std::chrono::milliseconds const period) noexcept
        {
            // max_age 0 selects halving at every update (see update)
            if (max_age.count() <= 0 || period.count() <= 0)
                return 0;
            return static_cast<std::uint32_t>(
                (std::max) (max_age.count() / period.count(),
                    static_cast<std::chrono::milliseconds::rep>(1)));
        }
    }    // namespace

    adaptive_spin_tuner::adaptive_spin_tuner(
        std::chrono::milliseconds const period, float const wake_cost,
        float const spin_weight, std::chrono::milliseconds const max_age,
        bool const tune_rounds_scale, bool const tune_sentinel)
      : period_(period)
      , wake_cost_(wake_cost)
      , spin_weight_(spin_weight)
      , max_age_updates_(updates_within(max_age, period))
      , tune_rounds_scale_(tune_rounds_scale)
      , tune_sentinel_(tune_sentinel)
    {
        HPX_ASSERT(period.count() > 0 && wake_cost >= 0.0f &&
            spin_weight >= 0.0f && max_age.count() >= 0);
    }

    std::span<std::string_view const> adaptive_spin_tuner::settings()
        const noexcept
    {
        // the spin time always, then the rounds scale and the sentinel if
        // the tuner chooses them, in this order
        static constexpr std::string_view spin = "hpx.min_idle_backoff_time";
        static constexpr std::string_view rounds =
            "hpx.idle_backoff_rounds_scale";
        static constexpr std::string_view sentinel =
            "hpx.scheduler_policy.idle_sentinel";
        static constexpr std::string_view names[4][3] = {
            {spin}, {spin, rounds}, {spin, sentinel}, {spin, rounds, sentinel}};

        std::size_t const which =
            (tune_rounds_scale_ ? 1 : 0) + (tune_sentinel_ ? 2 : 0);
        std::size_t const count =
            1 + (tune_rounds_scale_ ? 1 : 0) + (tune_sentinel_ ? 1 : 0);
        return {names[which], count};
    }

    void adaptive_spin_tuner::attach(scheduler_tuning_parameters& parameters)
    {
        // the setting exists only with HPX_WITH_THREAD_MANAGER_IDLE_BACKOFF;
        // without it there is nothing to tune
        spin_time_ = parameters.find("hpx.min_idle_backoff_time");
        if (spin_time_ == scheduler_tuning_parameters::npos)
            return;

        // The wake cost of each worker is fixed here, before the tuner
        // changes any spin time: with wake_cost 0 it is the spin time the
        // worker was configured with (50 us by default), at least 1 us so
        // that a configuration without a spin doesn't make sleeping free.
        std::size_t const num_workers = parameters.num_workers();
        worker_wake_cost_.resize(num_workers);
        for (std::size_t w = 0; w != num_workers; ++w)
        {
            // the configured spin time is how long a sleep lasts at least
            worker_wake_cost_[w] = wake_cost_ > 0.0f ?
                wake_cost_ :
                (std::max) (parameters.get<float>(w, spin_time_), 1.0f);
        }

        // Both are optional: without hpx.max_idle_backoff_time the model
        // takes a longest step of 1000 us, without
        // hpx.idle_backoff_rounds_scale it never tunes the rounds (see
        // decide_spin). Unless it is to tune them
        // (hpx.scheduler_tuner.adaptive-spin.tune_rounds_scale), it leaves
        // the scale as configured and the rounds out of the model, as in
        // normal mode: a scale saves idle CPU time on mostly idle pools, but
        // its shorter rounds send the idle workers through the backoff steps,
        // where they steal more and may sleep at once, which costs busy
        // fine-grained programs with many workers.
        max_time_ = parameters.find("hpx.max_idle_backoff_time");
        rounds_scale_ = tune_rounds_scale_ ?
            parameters.find("hpx.idle_backoff_rounds_scale") :
            scheduler_tuning_parameters::npos;
        // The model prices the rounds before a step as the scale times the
        // step's period (section 1), so a worker without a scale (0, the
        // default: the old count of rounds before every step) starts at 1.
        if (rounds_scale_ != scheduler_tuning_parameters::npos)
        {
            for (std::size_t w = 0; w != num_workers; ++w)
            {
                if (parameters.get<float>(w, rounds_scale_) <= 0.0f)
                {
                    parameters.set<float>(w, rounds_scale_, 1.0f);
                }
            }
        }
        // the cap of the rounds before a step (hpx.fast_idle_cap_time, for
        // the whole pool), which the tuner doesn't change: it shortens the
        // rounds the scale would make
        cap_time_ = parameters.find("hpx.fast_idle_cap_time");

        // The pool's sentinel (hpx.scheduler_policy.idle_sentinel, section
        // 7), only if the tuner is to choose it and the pool's scheduler has
        // the setting; the tuner starts from the configured value.
        sentinel_ = tune_sentinel_ ?
            parameters.find("hpx.scheduler_policy.idle_sentinel") :
            scheduler_tuning_parameters::npos;
        sentinel_losses_ = 0;
        sentinel_off_updates_ = 0;
        sentinel_probing_ = false;

        // all counts start at 0; the first update reads the counters as
        // they are then, which includes everything counted since the
        // workers started (last_ is 0 here)
        periods_.assign(num_workers, periods_type{});
        rounds_periods_.assign(num_workers, periods_type{});
        last_.assign(num_workers, readings_type{});
        last_spun_.assign(num_workers, periods_type{});
        fresh_.assign(num_workers, 0);
        age_.assign(num_workers, 0);
    }

    std::chrono::milliseconds adaptive_spin_tuner::period() const
    {
        return spin_time_ == scheduler_tuning_parameters::npos ?
            std::chrono::milliseconds(0) :
            period_;
    }

    double adaptive_spin_tuner::spin_cost(
        std::span<std::uint32_t const> const periods, std::uint32_t const steps,
        float const wake_cost, float const spin_weight) noexcept
    {
        // This is timeline_cost with scale 0 and the end times of
        // end_of_period, in closed form (the two agree, see the tests).
        //
        // A spin of steps steps lasts 1 + 2 + ... + 2^(steps-1) us, the sum
        // of a geometric series: 2^steps - 1 us (50 us, 6 steps: 63 us).
        double const spin = std::ldexp(1.0, static_cast<int>(steps)) - 1.0;
        double cost = 0.0;
        for (std::size_t i = 0; i != periods.size(); ++i)
        {
            // periods[i] ended in step i, so after n = i + 1 steps
            auto const n = static_cast<std::uint32_t>(i + 1);
            if (n <= steps)
            {
                // Ended within the spin, in step n - 1: the steps before it
                // took 2^(n-1) - 1 us and step n - 1 lasts 2^(n-1) us, so the
                // period ended after 2^(n-1) - 1 to 2^n - 1 us. Taken in the
                // middle of that step: 2^(n-1) - 1 + 2^(n-1) / 2 =
                // 1.5 * 2^(n-1) - 1 us, all of it awake (step 3: 11 us).
                double const length =
                    1.5 * std::ldexp(1.0, static_cast<int>(n - 1)) - 1.0;
                cost += periods[i] * static_cast<double>(spin_weight) * length;
            }
            else
            {
                // Ended after the spin: the whole spin was awake, and each of
                // the steps steps to n - 1 was a timed wait of its own, a
                // wake up each (n - steps - 1 ran out, the last one was ended
                // by the notification). Without a spin the worker sleeps for
                // the longest period at once, a single wake up, whatever n.
                // With wake_cost 50 and a spin of 6 steps, a period that ended
                // in step 9 costs 63 + 4 * 50 = 263; without a spin 50.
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
        // tried from no spin up; only a strictly lower cost wins, so of
        // several equal ones the shortest spin stays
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
        // The nominal period of step i (us), at most max_period: with the
        // default 1000 us steps 0 to 9 last 1, 2, ..., 512 us and step 10
        // and later 1000 us (not 1024). The exponent is limited to 30 only
        // so that the power stays finite for any i; max_period limits it
        // long before that.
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

        // How long the worker spends in step i itself (without the rounds
        // before it): its nominal period, or without a spin (steps 0)
        // max_period for every step, since such a worker sleeps for the
        // longest period at once (rule 7 of scheduling_policy).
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
        // Walk the idle period from its start (now = 0) through the phases of
        // the timeline, rounds(0) step(0) rounds(1) step(1) ..., until the
        // phase in which it ends (end_us), adding up the time awake and the
        // wake ups on the way. now is the time at which the current phase
        // starts.
        //
        // An example, wake_cost 50, spin_weight 1, scale 0 (normal mode), a
        // period that ends after 20 us:
        // - spin of 2 steps: steps 0 and 1 spun (3 us awake), steps 2 (3 to
        //   7 us), 3 (7 to 15 us) and 4 (15 to 31 us) slept, the last one
        //   ended by the notification: 3 + 3 * 50 = 153;
        // - spin of 5 steps: steps 0 to 4 last until 31 us, the period ends
        //   in the spin: 20 us awake, cost 20;
        // - no spin: one sleep of max_period, ended by the notification:
        //   cost 50.
        // With scale 1 (fast idle mode) each step is preceded by rounds as
        // long as the step: the rounds and steps 0 to 2 take 14 us, the
        // rounds before step 3 last from 14 to 22 us, so the same 20 us end
        // in them, awake, cost 20 whatever the spin.
        double awake = 0.0;
        double wakes = 0.0;
        double now = 0.0;
        // The last step repeats (a worker stays in its longest step): i
        // counts the phases walked, step is i limited to the last step. 4096
        // steps of max_period are seconds, far beyond the end of any counted
        // period (the last step counter's middle is a few milliseconds); the
        // bound only stops the walk if all lengths are 0.
        for (std::uint32_t i = 0; i != 4096; ++i)
        {
            std::uint32_t const step =
                (std::min) (i, static_cast<std::uint32_t>(max_spin_steps));

            // The empty rounds before the step, awake: scale times the step's
            // period (scheduler_base::idle_round_limit turns the same
            // product into a number of rounds). If the period ends in them,
            // only the part up to the end counts.
            double const rounds =
                rounds_length(step, scale, max_period, cap_us);
            if (end_us <= now + rounds)
            {
                awake += end_us - now;
                break;
            }
            awake += rounds;
            now += rounds;

            // The step: the first steps steps are spun (awake, the spin ends
            // as soon as there is work, so only the part up to the end
            // counts), the others slept. A slept step costs one wake up,
            // whether its timed wait ran out (the worker wakes up to look
            // for work and goes on with the next step) or the notification
            // for the new work ended it; the time asleep costs nothing.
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
        // a microsecond awake weighs spin_weight, a wake up wake_cost
        return static_cast<double>(spin_weight) * awake +
            static_cast<double>(wake_cost) * wakes;
    }

    double adaptive_spin_tuner::end_of_period(std::uint32_t const step,
        bool const in_rounds, std::uint32_t const steps, float const scale,
        double const max_period, double const cap_us) noexcept
    {
        // A worker without a spin runs the rounds before step 0 and then
        // sleeps for max_period at once; its periods are counted in the step
        // their idle time ends in on the ladder of 1, 2, 4 ... us, from the
        // start of the sleep and without rounds
        // (scheduling_policy::step_of_idle_time, also for the rounds after a
        // sleep that ran out). So such a period ended after the rounds
        // before step 0 and the middle of that step of the ladder: step 6
        // with scale 2 after 2 + 63 + 32 = 97 us, not after the rounds of
        // steps 0 to 6 as well (349 us). Only the periods it ended in the
        // rounds before step 0 are placed as a spinning worker's.
        if (steps == 0 && !(in_rounds && step == 0))
        {
            double ladder = 0.0;
            for (std::uint32_t i = 0; i != step; ++i)
            {
                ladder += step_period(i, max_period);
            }
            return rounds_length(0, scale, max_period, cap_us) + ladder +
                step_period(step, max_period) / 2;
        }

        // For a spinning worker the steps are those of the ladder whatever
        // the spin: a spun and a slept step have the same nominal length, so
        // the spin doesn't move the phases.
        //
        // start: when the rounds before the given step begin, after the
        // rounds (scale * p_i) and the step (p_i) of each earlier step i.
        double start = 0.0;
        for (std::uint32_t i = 0; i != step; ++i)
        {
            start += rounds_length(i, scale, max_period, cap_us) +
                step_period(i, max_period);
        }

        // The middle of the phase the period was counted in: of the rounds
        // before the step (start to start + rounds), or of the step itself
        // (start + rounds to start + rounds + period). Scale 0, step 3:
        // start 1 + 2 + 4 = 7 us, middle of the step 7 + 8 / 2 = 11 us (the
        // 1.5 * 2^(n-1) - 1 of spin_cost). Scale 1, step 3: start
        // 2 * 7 = 14 us, the rounds last 8 us, their middle is 18 us, that
        // of the step 14 + 8 + 4 = 26 us.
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
        // When work showed up doesn't depend on how the worker waited for it,
        // so each period is placed on the timeline once, by the setting it
        // was counted with (current_steps, current_scale), and then priced
        // with the candidate (steps, scale): the periods seen so far, had
        // the worker waited for them that way. Comparing the candidates
        // with the current setting on the same periods makes the cost a
        // relative measure; its absolute value means nothing.
        //
        // The cost is the sum, over the phases, of the number of periods
        // counted in the phase times the cost of one period ending in its
        // middle.
        double cost = 0.0;
        auto const add = [&](std::span<std::uint32_t const> const periods,
                             bool const in_rounds_) {
            for (std::size_t i = 0; i != periods.size(); ++i)
            {
                // most phases are empty; skip their walk
                if (periods[i] == 0)
                    continue;
                double const end =
                    end_of_period(static_cast<std::uint32_t>(i), in_rounds_,
                        current_steps, current_scale, max_period, cap_us);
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
        // Step i lasts 2^i us and is spun if that is shorter than spin_time
        // (rule 6 of scheduling_policy), so this is the smallest s with
        // 2^s >= spin_time: 50 us spins 6 steps (1 to 32 us), 64 us also 6,
        // 65 us 7; 1 us or less none. The bound of 31 keeps the shift
        // within an int for any spin time.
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
        // The steps before the first one of 2^steps us: 2^steps itself is
        // the shortest spin time that spins steps steps, so
        // steps_of_spin_time(spin_time_of_steps(s)) == s. 0 steps is 1 us,
        // which the scheduler takes as no spin (rule 7: sleep at once).
        return static_cast<float>(std::ldexp(1.0, static_cast<int>(steps)));
    }

    void adaptive_spin_tuner::update(scheduler_tuning_counters const& counters,
        scheduler_tuning_parameters& parameters)
    {
        if (spin_time_ == scheduler_tuning_parameters::npos)
            return;

        // the time the sentinel spun and the wake ups its finds saved since
        // the last update, over all workers (tune_sentinel, section 7)
        bool const sentinel_tuned =
            sentinel_ != scheduler_tuning_parameters::npos;
        double sentinel_cost = 0.0;
        double sentinel_saving = 0.0;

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
            //
            // With halving at every update, a worker whose idle periods end
            // at a steady r per update holds r + r/2 + r/4 + ... = 2r of
            // them, so it reaches min_periods (16) with r = 8 per update.
            auto& periods = periods_[w];
            auto& rounds_periods = rounds_periods_[w];
            auto& last = last_[w];
            bool const halve_now = max_age_updates_ == 0;
            // seen: the periods held after this update (decides whether
            // to decide without a maximum age); added: the new ones
            std::uint64_t seen = 0;
            std::uint64_t added = 0;
            // the sentinel's new spins, weighed by their periods (us), and
            // its new finds (tune_sentinel)
            double const max_period = !sentinel_tuned ||
                    max_time_ == scheduler_tuning_parameters::npos ?
                1000.0 :
                static_cast<double>(parameters.get<float>(w, max_time_));
            double sentinel_spun_us = 0.0;
            std::uint64_t sentinel_found = 0;
            for (std::size_t i = 0; i != scheduler_tuning_counters::steps; ++i)
            {
                // The counters only grow (by one per event, written by the
                // worker alone), and wrap around at 2^32. The new events
                // since the last reading are value - last in unsigned
                // arithmetic, which is right across a wrap as long as fewer
                // than 2^32 events happen between two updates.
                std::uint32_t const found = counters.get_step(
                    w, scheduler_step_counter::spin_found_work, i);
                std::uint32_t const woken =
                    counters.get_step(w, scheduler_step_counter::woken_up, i);
                std::uint32_t const sentinel = counters.get_step(
                    w, scheduler_step_counter::sentinel_found_work, i);
                std::uint32_t const in_rounds = counters.get_step(
                    w, scheduler_step_counter::rounds_found_work, i);
                std::uint32_t const fresh_sentinel =
                    static_cast<std::uint32_t>(sentinel - last[2][i]);
                std::uint32_t const fresh =
                    static_cast<std::uint32_t>(found - last[0][i]) +
                    static_cast<std::uint32_t>(woken - last[1][i]) +
                    fresh_sentinel;
                std::uint32_t const fresh_rounds =
                    static_cast<std::uint32_t>(in_rounds - last[3][i]);
                // decay (a shift halves and drops a count of 1), then add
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

                if (sentinel_tuned)
                {
                    // The last step counts the later ones as well, which
                    // reach max_period: a spin there is charged that (with
                    // the default 1000 us, the period of step 10 anyway).
                    std::uint32_t const spun = counters.get_step(
                        w, scheduler_step_counter::sentinel_spun, i);
                    double const period =
                        i + 1 == scheduler_tuning_counters::steps ?
                        max_period :
                        step_period(static_cast<std::uint32_t>(i), max_period);
                    sentinel_spun_us +=
                        static_cast<std::uint32_t>(spun - last_spun_[w][i]) *
                        period;
                    sentinel_found += fresh_sentinel;
                    last_spun_[w][i] = spun;
                }
            }
            sentinel_cost +=
                static_cast<double>(spin_weight_) * sentinel_spun_us;
            sentinel_saving += static_cast<double>(worker_wake_cost_[w]) *
                static_cast<double>(sentinel_found);

            // The step a period ended in means a different idle time under
            // other settings (settings_cost reads the periods with the
            // current spin and scale), so the periods collected under the
            // settings a decision replaces are dropped, not kept with the
            // new settings.
            auto const drop_periods = [&] {
                periods.fill(0);
                rounds_periods.fill(0);
            };

            if (halve_now)
            {
                if (seen >= min_periods &&
                    decide_spin(w, periods, rounds_periods, parameters))
                {
                    drop_periods();
                }
                continue;
            }

            // with a maximum age: decide once min_periods new periods were
            // collected, then halve (or drop them if the settings changed);
            // halve without a decision once max_age has passed
            fresh_[w] += added;
            ++age_[w];
            bool const decide = fresh_[w] >= min_periods;
            if (decide && decide_spin(w, periods, rounds_periods, parameters))
            {
                drop_periods();
                fresh_[w] = 0;
                age_[w] = 0;
            }
            else if (decide || age_[w] >= max_age_updates_)
            {
                for (auto& p : periods)
                    p >>= 1;
                for (auto& p : rounds_periods)
                    p >>= 1;
                fresh_[w] = 0;
                age_[w] = 0;
            }
        }

        if (sentinel_tuned)
        {
            decide_sentinel(sentinel_cost, sentinel_saving, parameters);
        }
    }

    bool adaptive_spin_tuner::decide_spin(std::size_t const w,
        periods_type const& periods, periods_type const& rounds_periods,
        scheduler_tuning_parameters& parameters)
    {
        // the worker's spin in steps; a configured spin time longer than
        // the last step is taken as spinning through all of them
        std::uint32_t const current =
            (std::min) (steps_of_spin_time(
                            parameters.get<float>(w, spin_time_)),
                max_spin_steps);
        // the longest step, in us (1000 if the setting doesn't exist)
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

        // The current setting is the first best: a candidate replaces it
        // only if it is strictly cheaper, so of equal ones the current one
        // stays. Then every candidate is priced on the same periods (see
        // settings_cost): 11 spins (0 to 10 steps) times the 7 scales in
        // fast idle mode, 11 otherwise, each a walk of at most 22 phases of
        // a dozen steps or so. This runs on the update, off the path of a
        // worker looking for work.
        double const current_cost = cost(current, current_scale);
        std::uint32_t best_steps = current;
        float best_scale = current_scale;
        double best_cost = current_cost;
        // The rounds cost as much in the model as a spin of the same length,
        // but they look at the queues of every victim and so slow down the
        // other workers (more so the more of them are awake): of several
        // settings that cost the same, the one with the smallest scale wins,
        // so the scales are tried from the smallest up.
        //
        // A worker sleeps once a step's period reaches its spin time, and
        // the periods grow up to max_period only: a spin time longer than
        // that never ends. So the spins tried are those of at most
        // max_period (2^steps us, see spin_time_of_steps).
        std::uint32_t longest_spin = 0;
        while (longest_spin != max_spin_steps &&
            static_cast<double>(spin_time_of_steps(longest_spin + 1)) <=
                max_period)
        {
            ++longest_spin;
        }
        auto const try_steps = [&](float const scale) {
            for (std::uint32_t steps = 0; steps <= longest_spin; ++steps)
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

        // Move only for a clear gain, so that noise doesn't make the
        // settings flip between two values: the best candidate must cost
        // less than 95% of the current setting. If the current cost is 0
        // (all periods ended where the current setting charges nothing),
        // nothing can beat it.
        if (best_cost >= 0.95 * current_cost)
            return false;

        // The new values apply to the worker's next idle period: the
        // scheduler reads the spin time at every backoff step and rebuilds
        // its round limits when it sees a new scale (see
        // scheduler_base::idle_round_limit).
        bool changed = false;
        if (best_steps != current)
        {
            parameters.set<float>(
                w, spin_time_, spin_time_of_steps(best_steps));
            changed = true;
        }
        if (rounds_seen && best_scale != current_scale)
        {
            parameters.set<float>(w, rounds_scale_, best_scale);
            changed = true;
        }
        return changed;
    }

    void adaptive_spin_tuner::decide_sentinel(double const cost,
        double const saving, scheduler_tuning_parameters& parameters)
    {
        // The sentinel paid in this update if the wake ups its finds saved
        // come to at least 95% of the time it spun, the margin of
        // decide_spin; an update without a spin of the sentinel costs
        // nothing and pays (section 7).
        bool const paid = !(cost > 0.0 && saving < 0.95 * cost);

        // c. the update after a probe: the sentinel stays on if it paid in
        // the probe's update, otherwise it is turned off again
        if (sentinel_probing_)
        {
            sentinel_probing_ = false;
            sentinel_losses_ = 0;
            sentinel_off_updates_ = 0;
            if (!paid)
            {
                parameters.set_all<std::uint32_t>(sentinel_, 0);
            }
            return;
        }

        // a. on: turned off after sentinel_drop_after updates in a row in
        // which it didn't pay
        if (parameters.get<std::uint32_t>(sentinel_) != 0)
        {
            sentinel_losses_ = paid ? 0 : sentinel_losses_ + 1;
            if (sentinel_losses_ == sentinel_drop_after)
            {
                parameters.set_all<std::uint32_t>(sentinel_, 0);
                sentinel_losses_ = 0;
                sentinel_off_updates_ = 0;
            }
            return;
        }

        // b. off: on for one update every sentinel_probe_every updates, to
        // see whether it pays by then
        if (++sentinel_off_updates_ == sentinel_probe_every)
        {
            parameters.set_all<std::uint32_t>(sentinel_, 1);
            sentinel_probing_ = true;
            sentinel_off_updates_ = 0;
        }
    }
}    // namespace hpx::threads::policies
