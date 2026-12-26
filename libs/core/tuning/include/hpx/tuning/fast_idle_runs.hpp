//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file
/// The measurement of the runs of fast idle rounds of a running pool, from
/// which the cap of the rounds follows (derive_idle_cap), and where the caps
/// of a configuration's pool sizes go in the idle tuning table.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/tuning/tuning_table.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <optional>
#include <string>
#include <vector>
#endif

namespace hpx::tuning {

    /// The cap the runs are measured under, in microseconds. A process can
    /// fall into a state in which most workers stay awake and the rounds
    /// run several times slower; which state it falls into depends on where
    /// its data lands, so the processes of the same program all land in the
    /// same one. A cap keeps that state from forming: the workers step back
    /// after a short run, so few of them are awake at a time. This cap is
    /// short enough for that, a tenth of HPX's default longest backoff step,
    /// and long enough for runs of many rounds; the rate of rounds measured
    /// under it gives the time of a full run (fast_idle_run_us).
    HPX_CXX_CORE_EXPORT inline constexpr double fast_idle_measuring_cap_us =
        100.0;

    /// A cap that never cuts a run, for the measurements that check whether
    /// a pool has the slower state (HPX measures the runs only with a cap
    /// set).
    HPX_CXX_CORE_EXPORT inline constexpr double fast_idle_uncapped_us = 1e9;

    /// The rounds of a full run of fast idle rounds before a backoff step
    /// (each empty round adds 1/1024 of hpx.max_idle_loop_count).
    HPX_CXX_CORE_EXPORT inline constexpr double fast_idle_rounds_per_run =
        1024.0;

    /// The workload the runs are measured under, as long as the given time:
    /// bursts of 16 tasks of 10 us each (task size medium) on the given
    /// pool, each after 20 ms of silence, in which the idle workers run
    /// their fast idle rounds and backoff steps. Of the burst workloads
    /// tried, this one made a process fall into the slower state most often.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void run_idle_bursts(
        threads::thread_pool_base& pool,
        std::chrono::steady_clock::duration length);

    /// The runs of fast idle rounds one worker measured in a span of time.
    HPX_CXX_CORE_EXPORT struct worker_fast_idle_runs
    {
        std::size_t worker = 0;
        std::int64_t count = 0;      ///< the runs
        std::int64_t rounds = 0;     ///< their rounds together
        std::int64_t time_ns = 0;    ///< their time together
    };

    /// The runs of each worker of the pool under run_idle_bursts: the pool
    /// in fast idle mode runs the workload for warm_up, then for measured,
    /// and each worker's runs in that second span are returned. The pool's
    /// cap of the rounds has to be set (hpx.fast_idle_cap_time, see
    /// fast_idle_measuring_cap_us); the pool leaves fast idle mode after,
    /// also if the measurement throws.
    /// Run from a task of the runtime, as its bursts are tasks.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<worker_fast_idle_runs>
    measure_fast_idle_runs(threads::thread_pool_base& pool,
        std::chrono::steady_clock::duration warm_up = std::chrono::milliseconds(
            200),
        std::chrono::steady_clock::duration measured = std::chrono::seconds(1));

    /// The time of a full run of the worker (fast_idle_rounds_per_run at its
    /// rate of rounds), in microseconds; nothing without runs.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::optional<double> fast_idle_run_us(
        worker_fast_idle_runs const& runs);

    /// The times of a full run of the workers that measured runs, in
    /// microseconds (one child's or process's entry of derive_idle_cap's
    /// run_us).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<double> fast_idle_run_us(
        std::vector<worker_fast_idle_runs> const& runs);

    /// A worker's runs as one line of text, and back (for a child process
    /// and its parent): "runs <worker> <count> <rounds> <time in ns>".
    /// fast_idle_runs_from_line returns nothing for a line that isn't one.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string to_line(
        worker_fast_idle_runs const& runs);
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::optional<worker_fast_idle_runs>
    fast_idle_runs_from_line(std::string const& line);

    /// The rows of one configuration: the row for pools of any size and,
    /// for each pool size the cap was measured for, a row with that cap
    /// alone (a row of a size holds only what differs from the row for any
    /// size, which the runtime falls back to). A cap that two or more sizes
    /// agree on goes to the row for any size instead, with the reasons of
    /// all of them; else each size keeps its row.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<tuning_row> place_idle_caps(
        tuning_row any_size, std::vector<tuning_row> cap_rows);
}    // namespace hpx::tuning
