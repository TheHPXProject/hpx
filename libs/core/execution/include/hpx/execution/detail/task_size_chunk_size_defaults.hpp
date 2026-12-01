//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::execution::experimental::detail {

    /// \cond NOINTERNAL
    // The parameters a task_size_chunk_size uses unless it is given others.
    // They are compiled into the library, so that changing them recompiles
    // only its source file, and the runtime replaces them at startup with
    // hpx.task_size_chunk_size.min_chunk_time_us,
    // hpx.task_size_chunk_size.chunks_per_core and
    // hpx.task_size_chunk_size.copy_bytes_per_ns, if they are not empty.
    HPX_CXX_CORE_EXPORT struct task_size_chunk_size_defaults
    {
        std::chrono::nanoseconds min_chunk_time;
        std::size_t chunks_per_core;

        // The number of bytes a core copies in a nanosecond, from which the
        // algorithms that copy trivially copyable elements derive the number
        // of elements a copy handles in the time of a nano task.
        std::size_t copy_bytes_per_ns;
    };

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT task_size_chunk_size_defaults
    get_task_size_chunk_size_defaults() noexcept;

    // A chunks_per_core or copy_bytes_per_ns of 0 is taken as 1.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_task_size_chunk_size_defaults(
        task_size_chunk_size_defaults const& defaults) noexcept;

    // The rate at which a core copies the data of a loop whose whole
    // footprint is at most max_footprint: the size of a shared cache, or the
    // largest std::size_t for data in memory.
    HPX_CXX_CORE_EXPORT struct memory_rate
    {
        std::size_t max_footprint;
        std::size_t bytes_per_ns;
    };

    // The rates by footprint, by ascending max_footprint (at most eight are
    // kept); empty, copy_bytes_per_ns is the rate for every footprint. The
    // runtime sets them at startup from the last cache level of the topology
    // that more than one core shares, with that level's entry
    // (hpx.task_size_chunk_size.copy_bytes_per_ns_l<level>, l3 on most
    // machines), and from _memory. A rate of 0 is taken as 1.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_memory_rates(
        std::vector<memory_rate> const& rates) noexcept;

    // The rate at which a core copies the data of a loop of the given
    // footprint (the bytes all its iterations read and write), in bytes per
    // nanosecond: that of the first of the memory rates the footprint fits,
    // else copy_bytes_per_ns.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::size_t get_copy_bytes_per_ns(
        std::size_t footprint) noexcept;

    // The minimal time of an iteration that calls a function on the elements
    // it reads and writes, whatever its bytes take to move
    // (hpx.task_size_chunk_size.min_iteration_time_ps); zero, the time of an
    // iteration is that of its bytes.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::chrono::nanoseconds::rep
    get_min_iteration_time_ps() noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_min_iteration_time_ps(
        std::chrono::nanoseconds::rep ps) noexcept;

    // What each core a loop runs on costs it (waking it up, handing it its
    // chunks, joining it), from which the number of cores follows as the
    // square root of the loop's run time on one core over this cost
    // (hpx.task_size_chunk_size.core_cost_ns); zero, a core is added for
    // each chunks_per_core chunks of min_chunk_time.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::chrono::nanoseconds
    get_core_cost() noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_core_cost(
        std::chrono::nanoseconds cost) noexcept;

    // What starting the cores of a loop costs it (waking the workers,
    // starting the region), below which a loop runs on the calling thread
    // (hpx.task_size_chunk_size.start_cost_ns); zero, no such limit.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::chrono::nanoseconds
    get_start_cost() noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_start_cost(
        std::chrono::nanoseconds cost) noexcept;

    // Restore the defaults compiled into the library, without any memory
    // rates and minimal run times for single executors.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void
    reset_task_size_chunk_size_defaults() noexcept;

    // The values configured for one executor with
    // hpx.task_size_chunk_size.<executor>.min_chunk_time_us, .core_cost_ns
    // and .start_cost_ns (pool_size 0, for every number of worker threads),
    // or for one number of its worker threads with
    // hpx.task_size_chunk_size.<executor>.<pool_size>; a negative value is
    // not configured.
    HPX_CXX_CORE_EXPORT struct executor_min_chunk_time
    {
        std::string executor;
        std::size_t pool_size;
        std::chrono::nanoseconds min_chunk_time = std::chrono::nanoseconds(-1);
        std::chrono::nanoseconds core_cost = std::chrono::nanoseconds(-1);
        std::chrono::nanoseconds start_cost = std::chrono::nanoseconds(-1);
    };

    // What running a loop on more than one core costs on an executor: the
    // minimal run time of a chunk, what each core costs and what starting
    // the cores costs, zero if not known. They are asked for together.
    HPX_CXX_CORE_EXPORT struct chunking_costs
    {
        std::chrono::nanoseconds min_chunk_time;
        std::chrono::nanoseconds core_cost;
        std::chrono::nanoseconds start_cost;
    };

    // The costs without the values of an executor: the global ones.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_costs
    get_default_chunking_costs() noexcept;

    // The costs configured for the executor with the given name and number
    // of worker threads, each from the entry for that number if it has one,
    // else from the one for all numbers, else the default.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_costs
    get_executor_chunking_costs(
        std::string_view executor, std::size_t pool_size) noexcept;

    // The minimal run time of a chunk configured for the executor with the
    // given name and number of worker threads: the entry for that number if
    // there is one, else the one for all numbers, else the default one.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::chrono::nanoseconds
    get_executor_min_chunk_time(
        std::string_view executor, std::size_t pool_size) noexcept;

    // Replace the values configured for the executors. Not thread safe: the
    // runtime calls it at startup, before any loop is chunked.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_executor_min_chunk_times(
        std::vector<executor_min_chunk_time> times);
    /// \endcond
}    // namespace hpx::execution::experimental::detail
