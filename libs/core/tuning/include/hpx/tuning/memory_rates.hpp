//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file memory_rates.hpp
/// The rates at which the calling core copies data and changes it in place,
/// for a footprint that fits a cache level or memory: what
/// task_size_chunk_size takes a loop's time on one core from (hpx_tune's
/// memory area; an application may measure them at startup). The rates the
/// cores of a level get together are in shared_rates.hpp.

#pragma once

#include <hpx/config.hpp>
#include <hpx/tuning/machine_description.hpp>
#include <hpx/tuning/statistics.hpp>
#include <hpx/tuning/tuned_setting.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <map>
#include <optional>
#include <string>
#include <vector>
#endif

namespace hpx::tuning {

    /// The rate of a copy of half of the footprint to the other half on the
    /// calling core, in bytes copied per nanosecond: the summary of repeats
    /// samples, each copying at least 64 MB in total, after 100 ms of
    /// copies (the buffers touched, the core at its clock).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT summary measure_copy_rate(
        std::size_t footprint_bytes, std::size_t repeats);

    /// The rate of a change of the footprint in place on the calling core
    /// (each 8-byte element read, incremented and written back, as replace
    /// or transform into its input do), in bytes changed per nanosecond:
    /// half of the bytes read and written, as for a copy, so that the two
    /// compare; repeats samples of at least 64 MB each, after a warm-up as
    /// for a copy.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT summary measure_in_place_rate(
        std::size_t footprint_bytes, std::size_t repeats);

    /// The highest cache level with rates of its own in task_size_chunk_size
    /// (a level above it counts as memory).
    HPX_CXX_CORE_EXPORT inline constexpr int max_memory_level = 3;

    /// The name of a level in the keys of task_size_chunk_size: "l1" to
    /// "l3", "memory" for 0.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string memory_level_name(
        int level);

    /// The key of a level's rate: hpx.task_size_chunk_size.
    /// copy_bytes_per_ns_<level name> for a copy, in_place_bytes_per_ns_<level
    /// name> for a change in place.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string memory_rate_key(
        int level, bool in_place);

    /// The level whose rate task_size_chunk_size takes for data in a cache,
    /// as the runtime finds it: the last level up to L3 that the topology
    /// describes, if more than one core shares it; none (level 0, all data
    /// at the memory rate) if that level is a core's own.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT cache_level shared_cache_level(
        std::vector<cache_level> const& caches);

    /// What is timed for a level: a footprint inside the level but outside
    /// the level below, four times the level below, at most half of the
    /// level; for memory (level 0) four times the largest cache. Only the
    /// shared level and memory become settings (task_size_chunk_size takes
    /// a loop's rate from the shared level if the loop's whole footprint
    /// fits it, or a core's own cache where only a few cores share that
    /// level, else from memory); the private levels' rates are timed for the
    /// report.
    HPX_CXX_CORE_EXPORT struct memory_footprint
    {
        int level = 0;            ///< 0 for memory
        std::size_t size = 0;     ///< the size of one cache of the level
        std::size_t cores = 0;    ///< the cores that share one
        std::size_t bytes = 0;    ///< the bytes the kernels read and write
    };

    /// The footprints of the levels up to L3 the topology describes, then
    /// memory's.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<memory_footprint>
    memory_footprints(std::vector<cache_level> const& caches);

    /// The rate of one kernel for one footprint on the calling core.
    HPX_CXX_CORE_EXPORT struct memory_rate
    {
        bool in_place = false;
        int level = 0;
        std::size_t bytes = 0;
        summary rate;
    };

    /// The copy and the change in place of each footprint on the calling
    /// core, repeats samples each; in_place_first times the change in place
    /// of a footprint before its copy (runs alternate it, so that neither
    /// kernel is favored by its position).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<memory_rate>
    measure_memory_rates(std::vector<memory_footprint> const& footprints,
        std::size_t repeats, bool in_place_first = false);

    /// A memory rate as one line of text, and back (for a child process and
    /// its parent): "rate <level> <bytes> <min> <median> <max>" for a copy,
    /// "in_place <level> ..." for a change in place. memory_rate_from_line
    /// returns nothing for a line that isn't one.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string to_line(
        memory_rate const& rate);
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::optional<memory_rate>
    memory_rate_from_line(std::string const& line);

    /// Per level, the median of the runs' medians of one kernel (runs:
    /// the rates of each run, a child of the tool or a repetition).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::map<int, double>
    median_memory_rates(
        std::vector<std::vector<memory_rate>> const& runs, bool in_place);

    /// The rate chosen for a level and kernel, why, and whether it is a
    /// setting (only the shared level's and memory's are).
    HPX_CXX_CORE_EXPORT struct memory_choice
    {
        int level = 0;
        bool in_place = false;
        double bytes_per_ns = 0.0;
        std::string reason;
        bool written = false;
    };

    /// The settings of task_size_chunk_size from the chosen rates
    /// (median_memory_rates): copy_bytes_per_ns_<level> and
    /// in_place_bytes_per_ns_<level> of the shared level and of memory,
    /// whole bytes per ns from 1 to 4096, and copy_bytes_per_ns (the rate
    /// for data in memory, as the default means); and the choice of every
    /// level and kernel with its reason. runs is the number of runs the
    /// rates are the median of.
    HPX_CXX_CORE_EXPORT struct memory_settings
    {
        std::vector<tuned_setting> settings;
        std::vector<memory_choice> choices;
    };

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT memory_settings derive_memory_settings(
        std::vector<memory_footprint> const& footprints, int shared_level,
        std::size_t runs, std::map<int, double> const& copy,
        std::map<int, double> const& in_place);
}    // namespace hpx::tuning
