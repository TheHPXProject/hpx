//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file microbenchmarks.hpp
/// \brief The measurements of the machine that need no HPX runtime: the
///        cost of a clock read, the rate of the scheduler's spin rounds, the
///        real length of short timed waits and the cost of waking a sleeping
///        thread.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/tuning/statistics.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <vector>
#endif

namespace hpx::tuning {

    /// How many times each measurement is repeated (the summaries are over
    /// these repeats).
    HPX_CXX_CORE_EXPORT struct microbenchmark_options
    {
        std::size_t repeats = 21;
    };

    /// The cost of one std::chrono::steady_clock::now(), in nanoseconds.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT summary measure_clock_read(
        microbenchmark_options const& options = {});

    /// The rate of the idle backoff's spin rounds on the calling thread, in
    /// rounds per microsecond: a round of
    /// scheduling_policy::calibration_pauses_per_round pauses and a relaxed
    /// load, as the scheduler calibrates its spin. The rate depends on the
    /// core the thread runs on (core types differ), so the caller pins the
    /// thread first.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT summary measure_spin_rate(
        microbenchmark_options const& options = {});

    /// The actual length of a timed wait of a condition variable that
    /// nobody notifies, for one requested length.
    HPX_CXX_CORE_EXPORT struct timed_wait
    {
        double requested_us = 0.0;
        summary actual_us;
    };

    /// The actual lengths of timed waits of 1, 2, 4, ... up to max_us
    /// microseconds. The shortest one is the shortest sleep of the machine:
    /// about the timer slack on Linux, a millisecond or more on Windows.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<timed_wait>
    measure_timed_waits(
        double max_us = 1024.0, microbenchmark_options const& options = {});

    /// The time from a notification to the notified thread running, in
    /// microseconds, for a thread that sleeps on a condition variable and for
    /// one that spins on a flag; their difference is the cost of a wake up
    /// outside the scheduler.
    HPX_CXX_CORE_EXPORT struct wake_cost
    {
        summary asleep_us;
        summary spinning_us;
    };

    /// Measure wake_cost with two threads of the operating system.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT wake_cost measure_wake_cost(
        microbenchmark_options const& options = {});

    /// How much idle workers that spin slow down a busy one: the time of a
    /// fixed compute kernel on the first processing unit of core 0 (where
    /// HPX puts its first worker thread) with nothing else running, and with
    /// threads spinning as an idle worker spins (rounds of
    /// scheduling_policy::calibration_pauses_per_round pauses and a relaxed
    /// load) on the first processing unit of other cores, as HPX places its
    /// worker threads (one per core): one neighbouring core, and all other
    /// cores. On the kernel's SMT sibling as well, for information (HPX
    /// leaves the siblings free by default). A slowdown is the ratio of the
    /// medians less 1, at least 0; -1 where it wasn't measured (a machine of
    /// one core, a core without a sibling). Its p is that of the one-sided
    /// rank test that the kernel is slower with the spinning threads than
    /// alone (rank_test_larger_p), 1 where it wasn't measured: the kernel's
    /// time varies between repeats (the clock of the core, the operating
    /// system), often by more than spinning neighbours take.
    HPX_CXX_CORE_EXPORT struct spin_cost
    {
        summary alone_ms;
        summary neighbour_ms;
        summary all_others_ms;
        summary sibling_ms;
        double neighbour = -1.0;
        double all_others = -1.0;
        double sibling = -1.0;
        double neighbour_p = 1.0;
        double all_others_p = 1.0;
        double sibling_p = 1.0;
        /// the cores spinning in all_others
        std::size_t spinning_cores = 0;
    };

    /// Measure spin_cost with threads of the operating system bound to the
    /// processing units of the given topology. The placements alternate
    /// within each repeat. A placement whose threads couldn't be bound as it
    /// says isn't measured (its slowdown stays -1); nothing is if the
    /// kernel's own thread couldn't be.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT spin_cost measure_spin_cost(
        threads::topology const& topo,
        microbenchmark_options const& options = {});

    /// The timer a timed wait waits for, in microseconds, as it is now; 0 if
    /// it isn't known. Windows: the system timer resolution
    /// (NtQueryTimerResolution), the finest that any process asked for, so
    /// it changes with the other processes (between about 1 and 15.6 ms).
    /// Linux: the calling thread's timer slack (prctl(PR_GET_TIMERSLACK),
    /// 50 us unless changed). Other systems: 0.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT double timer_resolution_us() noexcept;
}    // namespace hpx::tuning
