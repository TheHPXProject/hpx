//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The table of the cores a loop gets by its work
// (hpx.task_size_chunk_size.<executor>.<pool size>.cores_by_work_us): a
// sweep of fixed shapes of a few loops on the running pool, and the best
// table that gives more work never fewer cores, learned from it.

#pragma once

#include <hpx/config.hpp>
#include <hpx/tuning/ini_file.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <optional>
#include <string>
#include <vector>
#endif

namespace hpx::tuning {

    /// The executors the table is learned for, by the names their values
    /// are configured under: parallel_executor and
    /// suspending_fork_join_executor (whose entries the shared one reads as
    /// well).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string>
    chunk_table_executors();

    /// The loops of the sweep, by the work of an element they spread over:
    /// copy, find (of a value that isn't there), minmax_element, unique (of
    /// neighbours that are never equal) and merge (of two sorted halves),
    /// on random doubles.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string>
    chunk_table_loops();

    /// The time of one fixed shape of one loop: the loop of elements
    /// elements, its data placed (warm: the same loop ran right before with
    /// the same shape; foreign: a loop of one index per worker wrote the
    /// inputs right before, each index a block of another index; cold: a
    /// loop of one index per worker wrote a buffer larger than the caches
    /// right before), run on cores cores in the chunks task_size_chunk_size
    /// makes for that many cores (from its estimate of an iteration, with
    /// the algorithm's iteration factor, and the executor's values the
    /// runtime has), the median of its repetitions in microseconds.
    /// The placement is best effort: the executors may run several indices
    /// of the preparing loop on one worker, and the measured loop's chunks
    /// on other workers than those that wrote them, so foreign and cold
    /// data can be partly warm. work_us is the loop's work as
    /// task_size_chunk_size estimates it (its run time on one core).
    HPX_CXX_CORE_EXPORT struct table_shape_time
    {
        std::string executor;
        std::size_t pool_size = 0;
        std::string loop;
        std::size_t elements = 0;
        std::string placement;
        double work_us = 0.0;
        std::size_t cores = 0;
        double median_us = 0.0;
    };

    /// How the sweep runs.
    HPX_CXX_CORE_EXPORT struct chunk_table_options
    {
        /// the loops (see chunk_table_loops)
        std::vector<std::string> loops = chunk_table_loops();
        /// the numbers of elements of each loop
        std::vector<std::size_t> sizes = {4096, 16384, 65536, 262144, 1048576};
        /// the placements of the data: warm, foreign and cold
        std::vector<std::string> placements = {"warm", "foreign", "cold"};
        /// the repetitions of each shape, timed in turns over the shapes of
        /// a loop
        std::size_t repeats = 7;
        /// the buffer written for the cold placement, in bytes; 0 for twice
        /// the caches above the pool's processing units at their largest
        /// level, and at least twice the largest single cache
        std::size_t evict_bytes = 0;
    };

    /// Time the shapes of the loops on the executors of
    /// chunk_table_executors(), on all worker threads of the running
    /// runtime's default pool: for each loop, number of elements and
    /// placement, the loop on 1, 2, 4, ... cores and on all of them, each in
    /// the chunks task_size_chunk_size makes for those cores (so the
    /// runtime should have the chunking costs the table goes with). Must be
    /// called on an HPX thread. Throws std::invalid_argument for an unknown
    /// loop or placement.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<table_shape_time>
    measure_table_times(chunk_table_options const& options = {});

    /// A shape's time as one line of text, and back (for a child process
    /// that measures and its parent): "table <executor> <pool size> <loop>
    /// <elements> <placement> <work us> <cores> <median us>". The from_line
    /// returns nothing for a line that isn't one.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string to_line(
        table_shape_time const& time);
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::optional<table_shape_time>
    table_time_from_line(std::string const& line);

    /// The times of several runs (children of the tool) as one per shape:
    /// the median of the runs' medians and of their estimated work (the
    /// lower one of the two in the middle for an even number of runs). The
    /// times come in the order of their first appearance.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<table_shape_time>
    median_of_table_runs(std::vector<table_shape_time> const& times);

    /// A breakpoint of a table: from work_us microseconds of work on, a loop
    /// gets cores cores, up to the next breakpoint; one core below the
    /// first.
    HPX_CXX_CORE_EXPORT struct cores_by_work_breakpoint
    {
        double work_us = 0.0;
        std::size_t cores = 0;
    };

    /// The table of one executor and pool size learned from its times: the
    /// core counts that, chosen for each loop and number of elements in the
    /// order of their work and never fewer for more work, make the
    /// geometric mean of each case's time over its best (over all
    /// placements) smallest. Loops that no breakpoint can tell apart (less
    /// than a picosecond apart, or above the largest work a table may have)
    /// get their cores together. A breakpoint lies at the geometric mean of
    /// the works around a change of the cores, in whole picoseconds; a
    /// table that starts above one core starts at half the smallest work
    /// measured. Only the core counts
    /// measured for every case are chosen from. The times of other
    /// executors or pool sizes than those of the first are left out. Empty
    /// if there are no times, or if every loop is best on one core.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<cores_by_work_breakpoint>
    learn_cores_by_work(std::vector<table_shape_time> const& times);

    /// The loops of the given times without a work for some shape: their
    /// algorithm gave task_size_chunk_size no run time of an iteration, so
    /// learn_cores_by_work leaves those cases out. In the order of their
    /// first appearance.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string>
    loops_without_work(std::vector<table_shape_time> const& times);

    /// A table as the value of cores_by_work_us: "<work us>:<cores>,...",
    /// the work in whole picoseconds (up to six decimals, without trailing
    /// zeros), the runtime's precision. Breakpoints that end up less than a
    /// picosecond above the one before are merged (the later one's cores
    /// kept), so that the text is a table the runtime accepts.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string cores_by_work_text(
        std::vector<cores_by_work_breakpoint> const& table);

    /// Add the tables learned from the given times to the sections (as
    /// hpx.task_size_chunk_size.<executor>.<pool size>.cores_by_work_us,
    /// creating a section that doesn't exist yet): one per executor and
    /// pool size that has times, none where learn_cores_by_work gives no
    /// table.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void add_cores_by_work_settings(
        std::vector<ini_section>& sections,
        std::vector<table_shape_time> const& times);
}    // namespace hpx::tuning
