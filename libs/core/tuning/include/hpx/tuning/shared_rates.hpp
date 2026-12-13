//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file shared_rates.hpp
/// The rates that the first workers of a pool get together from the shared
/// last cache level and from memory, B(c): what a loop on c cores gets, where
/// the memory rates of task_size_chunk_size are what one core gets alone
/// (memory_rates.hpp). An application may measure them at startup.

#pragma once

#include <hpx/config.hpp>
#include <hpx/tuning/statistics.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace hpx::tuning {

    /// What measure_shared_rates measures.
    HPX_CXX_CORE_EXPORT struct shared_rate_options
    {
        /// the numbers of workers, the first ones of the default pool;
        /// empty: shared_rate_worker_counts() of the pool
        std::vector<std::size_t> workers;
        /// the levels: 3 for the last cache level shared by cores (its
        /// footprint as the memory area's, in each of its caches the
        /// workers use), 0 for memory (four times all of the machine's
        /// caches of that level)
        std::vector<int> levels = {3, 0};
        /// "region": the loop as a dynamic region of the
        /// suspending_fork_join_executor runs it, the footprint of all
        /// workers in chunks_per_core chunks per worker that the workers
        /// take as they come, loop after loop; "own": each worker on
        /// buffers of its own, again and again
        std::vector<std::string> placements = {"region", "own"};
        /// "copy": half of a footprint to the other half (bytes copied per
        /// ns); "in_place": each 8-byte element incremented (bytes changed
        /// per ns), the memory area's kernels
        std::vector<std::string> kernels = {"copy", "in_place"};
        /// the samples of each measurement, each of at least 64 MB per
        /// worker, after 100 ms of the kernel on all workers
        std::size_t repeats = 21;
        /// the chunks per worker of a region
        std::size_t chunks_per_core = 8;
    };

    /// The rate the given number of workers got together, in bytes per ns:
    /// the bytes of all of them over the time from the first start to the
    /// end of the slowest (own) or over the time of the regions (region).
    HPX_CXX_CORE_EXPORT struct shared_rate
    {
        std::string kernel;
        int level = 0;
        std::string placement;
        std::size_t workers = 0;
        /// the caches of the level and the NUMA domains the workers use
        std::size_t cache_domains = 0;
        std::size_t numa_domains = 0;
        std::size_t bytes_per_worker = 0;
        summary rate;
    };

    /// The worker counts measure_shared_rates takes by default for the
    /// running runtime's default pool: 1, 2, 4, ... within the first cache
    /// of the shared level and the cores that share it, whole caches (the
    /// first four, then those that fill NUMA domains), whole NUMA domains,
    /// and all workers. Must be called on an HPX thread.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::size_t>
    shared_rate_worker_counts();

    /// Measure the rates of the first workers of the running runtime's
    /// default pool (one worker per core, as hpx_tune's children run) on
    /// a suspending_fork_join_executor on their processing units. Where a
    /// worker is and which caches and NUMA domain it uses comes from its
    /// binding and the topology. Must be called on an HPX thread. Throws
    /// std::runtime_error if the regions don't run on the workers they
    /// were given.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<shared_rate>
    measure_shared_rates(shared_rate_options const& options = {});

    /// A shared rate as one line of text, and back (for a child process
    /// that measures and its parent): "shared_rate <kernel> <level>
    /// <placement> <workers> <cache domains> <NUMA domains> <bytes per
    /// worker> <count> <min> <q1> <median> <q3> <p90> <max>".
    /// shared_rate_from_line returns nothing for a line that isn't one.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string to_line(
        shared_rate const& rate);
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::optional<shared_rate>
    shared_rate_from_line(std::string const& line);
}    // namespace hpx::tuning
