//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file idle_settings.hpp
/// \brief The rules that turn the measurements of the machine into the
///        scheduler's idle settings.

#pragma once

#include <hpx/config.hpp>
#include <hpx/tuning/microbenchmarks.hpp>
#include <hpx/tuning/statistics.hpp>
#include <hpx/tuning/tuned_setting.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

namespace hpx::tuning {

    /// The measurements the idle rules use (see microbenchmarks.hpp).
    HPX_CXX_CORE_EXPORT struct idle_measurements
    {
        std::vector<timed_wait> timed_waits;
        wake_cost wake;
        /// what spinning idle workers take from a busy one (the tuner's
        /// spin_weight); not measured by default
        spin_cost spin;
        /// timer_resolution_us() when the timed waits were measured, 0 if
        /// not known; only named in the reasons, as it explains the shortest
        /// sleep
        double timer_resolution_us = 0.0;
    };

    /// HPX's defaults the rules start from and compare with.
    HPX_CXX_CORE_EXPORT struct idle_rule_options
    {
        /// hpx.min_idle_backoff_time: the spin, in microseconds
        double default_spin_us = 50.0;
        /// hpx.max_idle_backoff_time: the longest backoff step, in
        /// microseconds
        double default_max_backoff_us = 1000.0;
    };

    /// The shortest sleep of the machine in microseconds: the median actual
    /// length of the shortest timed wait measured, 0 if none was.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT double shortest_sleep_us(
        std::vector<timed_wait> const& waits) noexcept;

    /// The cost of a wake up in microseconds: the median time from a
    /// notification to a sleeping thread running, less than to a spinning
    /// thread seeing a flag; at least 0.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT double wake_cost_us(
        wake_cost const& wake) noexcept;

    /// The idle settings for the given measurements:
    ///
    /// - hpx.max_idle_backoff_time: the default, or the shortest sleep if
    ///   that is longer (a step can't be shorter than a sleep lasts),
    ///   rounded up to whole milliseconds then (a coarse timer, whose tick
    ///   each run sees a little differently);
    /// - hpx.min_idle_backoff_time (the spin): the shortest sleep, at least
    ///   the cost of a wake up, at most hpx.max_idle_backoff_time. A backoff
    ///   step shorter than the shortest sleep, slept, lasts as long as that
    ///   sleep, so it is spun instead; and spinning about as long as a wake
    ///   costs is the competitive rule of spinning before blocking. With a
    ///   coarse timer, a shortest sleep longer than the default longest step
    ///   (Windows: the 15.6 ms tick), the spin stays the default: a
    ///   notification wakes a sleeping worker after about the wake cost, so
    ///   the shortest sleep only says how long an idle worker stays asleep,
    ///   and spinning that long would keep every idle worker busy.
    ///
    /// The reason of hpx.max_idle_backoff_time names the timer resolution
    /// the waits were measured under, if it is known.
    ///
    /// Without measurements a setting keeps its default and says so.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<tuned_setting>
    derive_idle_settings(idle_measurements const& measured,
        idle_rule_options const& options = {});

    /// The settings of the given tuner of the local-priority-tuned-fifo
    /// scheduler for the given measurements, under the keys the tuner reads
    /// (hpx.scheduler_tuner.<key>); the runtime takes them from the idle
    /// tuning table's row of the scheduler and the tuner. The tuner is the
    /// one that names the row (hpx::threads::policies::idle_tuning_tuner:
    /// "adaptive-spin" for every list of parts with it), not the list. For
    /// "adaptive-spin":
    ///
    /// - hpx.scheduler_tuner.adaptive-spin.wake_cost: the cost of a wake up
    ///   (wake_cost_us), in microseconds with one decimal; without it the
    ///   tuner takes each worker's configured spin time as the cost.
    ///   Written only where the wake up was measured (a cost above 0). The
    ///   tuner decides by wake_cost / spin_weight alone, the longest spin
    ///   that pays against one wake up; the cost written is kept so that
    ///   this lies between min_break_even_us and max_break_even_us, with the
    ///   spin_weight below, or the tuner's default where that isn't
    ///   measured.
    /// - hpx.scheduler_tuner.adaptive-spin.spin_weight: the price of a
    ///   microsecond of spinning against one of a wake up. A spinning worker
    ///   costs the busy ones the slowdown it causes them (spin_cost), with
    ///   HPX's placement of one worker per core: the larger of one neighbouring
    ///   core and all other cores spinning, counting each only where its rank
    ///   test says the kernel is slower (p below significance; 0 otherwise), at
    ///   least min_spin_weight (on a machine where spinning takes nothing from
    ///   the busy cores the tuner would otherwise spin through every step),
    ///   with two decimals, and never below 0.01, so that wake_cost /
    ///   spin_weight is defined. Written only where the slowdown was measured.
    ///
    /// None for the other tuners.
    HPX_CXX_CORE_EXPORT struct tuner_rule_options
    {
        /// the smallest spin_weight written (0.01 if this is less)
        double min_spin_weight = 0.1;
        /// the p below which a slowdown counts
        double significance = 0.05;
        /// the range of wake_cost / spin_weight, in microseconds: below it
        /// a worker that stopped spinning finds no spin worth it again, so
        /// idle periods that a spin would end are slept through; above it
        /// idle workers keep spinning where sleeping would save the time
        double min_break_even_us = 200.0;
        double max_break_even_us = 400.0;
    };

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<tuned_setting>
    derive_tuner_settings(idle_measurements const& measured,
        std::string const& tuner, tuner_rule_options const& options = {});

    /// The options of the rule of the fast idle cap (derive_idle_cap).
    HPX_CXX_CORE_EXPORT struct idle_cap_options
    {
        /// the margin: the cap is this many times the low state's time of a
        /// run of fast idle rounds
        double margin = 1.1;
        /// a child run without a cap is in a slower state if its p90 is more
        /// than this many times the low state's: wider than the margin, as a
        /// pool's runs without a cap differ from its runs under the short cap
        /// of the measurement by more than the margin in the low state too;
        /// between the two groups such runs fall into: up to about 1.3 times
        /// the low state's in the same state, from about 1.45 in a slower one
        double slower_state_ratio = 1.35;
        /// hpx.fast_idle_cap_time's default, in microseconds: no cap
        double default_cap_us = 0.0;
    };

    /// The cap of the fast idle rounds of one pool size, and what the rule
    /// saw in the children it came from.
    HPX_CXX_CORE_EXPORT struct idle_cap
    {
        /// hpx.fast_idle_cap_time
        tuned_setting setting;
        /// per child, the p90 over its workers of their times of a run, in
        /// microseconds; 0 for a child that measured no run
        std::vector<double> child_p90_us;
        /// the child of the low state (the smallest p90), child_p90_us.size()
        /// if no child measured a run
        std::size_t low_child = 0;
        /// the children whose p90 is more than the margin above that of the
        /// low state: in another, slower state, not used
        std::size_t other_state = 0;
        /// per child run without a cap, the p90 over its workers of their
        /// times of a run, in microseconds; 0 for a child that measured no
        /// run; empty if no child ran without a cap
        std::vector<double> uncapped_p90_us;
        /// the children run without a cap that are in a slower state (their
        /// p90 more than slower_state_ratio times the low state's)
        std::size_t slower_state = 0;
    };

    /// The cap of the fast idle rounds (hpx.fast_idle_cap_time) for a pool
    /// size, from the children that ran the pool: per child, the time in
    /// microseconds of a full run of fast idle rounds before a backoff step,
    /// of each of its workers that measured runs (a worker without one left
    /// out).
    ///
    /// The cap is the margin times t_low, the p90 over the workers of the
    /// child with the smallest p90: the low state. A process can fall into
    /// a state whose rounds run several times slower, depending on where its
    /// data lands; the times should come from the low state (hpx_tune
    /// measures them under a short cap, which keeps the slower state from
    /// forming), and the smallest p90 of several children takes the least
    /// disturbed one. The cap then stops the slower state and leaves the low
    /// state's runs alone, but for its slowest tenth of the workers (the
    /// first worker of each NUMA domain, which polls more queues). Where
    /// there is no slower state the cap still cuts the steps of those
    /// workers, which can cost start latency in large pools; the overload
    /// below writes a cap only where a child run without a cap shows a
    /// slower state. Children whose p90 is more than the margin above t_low
    /// are counted as being in another state.
    ///
    /// Without a measured run the setting keeps its default (no cap) and
    /// says so.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT idle_cap derive_idle_cap(
        std::vector<std::vector<double>> const& run_us,
        idle_cap_options const& options = {});

    /// The cap of the fast idle rounds as above, written only where the pool
    /// has a slower state to stop: \a uncapped_run_us are the times of the
    /// children run without a cap, in the same form as \a run_us. If one of
    /// them is in a slower state (its p90 more than slower_state_ratio times
    /// t_low), the cap is derive_idle_cap's for \a run_us; otherwise the
    /// setting keeps its default (no cap) and says why, as a cap without a
    /// slower state only cuts the steps of the low state's slowest workers.
    /// Without a run measured without a cap the setting keeps its default
    /// too; with no children run without a cap (\a uncapped_run_us empty)
    /// the cap is derive_idle_cap's, unchecked.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT idle_cap derive_idle_cap(
        std::vector<std::vector<double>> const& run_us,
        std::vector<std::vector<double>> const& uncapped_run_us,
        idle_cap_options const& options = {});
}    // namespace hpx::tuning
