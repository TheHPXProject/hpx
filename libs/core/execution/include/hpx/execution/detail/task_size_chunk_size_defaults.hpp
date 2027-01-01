//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/topology.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <ratio>
#include <string>
#include <string_view>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::execution::experimental::detail {

    /// \cond NOINTERNAL
    // The functions below that set or reset a value (set_*, reset_*) are
    // meant for startup: the runtime calls them before its worker threads
    // start (runtime::init_global_data), and tests may call them while no
    // loop runs. They must not run concurrently with each other or with a
    // loop. Each value is stored on its own, and the smallest costs of the
    // executors (get_chunking_cost_bounds) are computed from all of them by
    // each such call, so concurrent calls may leave those out of date, and
    // a loop running meanwhile may get old and new values mixed.
    //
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

    // Whether min_chunk_time was configured
    // (hpx.task_size_chunk_size.min_chunk_time_us). Where it wasn't, the
    // executors of a kind with defaults of their own (the suspending
    // fork-join executors) get those, as for a cost of a core and of
    // starting the cores that isn't configured (zero).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_min_chunk_time_configured(
        bool configured) noexcept;

    // The rate at which a core copies the data of a loop whose whole
    // footprint is at most max_footprint: the size of a shared cache, or the
    // largest std::size_t for data in memory; and the rate at which it
    // changes such data in place (reads and writes the same elements), in
    // bytes changed per nanosecond, so that, as for a copy, the bytes an
    // iteration reads and writes take half a nanosecond each at a rate of 1.
    // An in-place rate of 0 is that of a copy: a loop that writes the
    // elements it reads skips the read for ownership of a separate output,
    // which makes it faster than a copy where the data is in memory or in a
    // shared cache.
    HPX_CXX_CORE_EXPORT struct memory_rate
    {
        std::size_t max_footprint;
        std::size_t bytes_per_ns;
        std::size_t in_place_bytes_per_ns = 0;
    };

    // Whether the cores the workers of a pool run on share a cache of
    // cache_cores cores: if it is that of at least half of them. The data of
    // a loop, whichever of its cores wrote it, is then likely in that cache.
    // Where each few cores have a last level of their own (the core
    // complexes of AMD's processors), most of the data that other cores of a
    // large pool wrote is in other caches, as slow to reach as memory.
    HPX_CXX_CORE_EXPORT constexpr bool is_cache_shared_by_pool(
        std::size_t const cache_cores, std::size_t const pool_cores) noexcept
    {
        return cache_cores > 1 && 2 * cache_cores >= pool_cores;
    }

    // The cache level whose rates loops of a footprint of at most
    // max_footprint take; level 0 if there is none.
    HPX_CXX_CORE_EXPORT struct cache_rate_level
    {
        int level = 0;
        std::size_t max_footprint = 0;
    };

    // The level whose rates the loops of a pool take, given the caches above
    // a processing unit (L1 to L3) and the number of cores the workers of the
    // pool run on: the last level, if more than one core shares it. If the
    // pool shares it (is_cache_shared_by_pool), all loops whose footprint fits
    // it take its rates. If only a few of the cores do, those that fit the
    // largest cache a core has to itself: they are short, and at the rate of
    // memory they would get more cores than they can use.
    HPX_CXX_CORE_EXPORT constexpr cache_rate_level get_cache_rate_level(
        std::array<hpx::threads::cache_info, 3> const& caches,
        std::size_t const pool_cores) noexcept
    {
        // the last level the topology knows
        auto const rend = caches.rend();
        auto const last = std::find_if(
            caches.rbegin(), rend, [](hpx::threads::cache_info const& cache) {
                return cache.size != 0 && cache.cores != 0;
            });
        if (last == rend || last->cores == 1)
        {
            return {};
        }

        int const level = static_cast<int>(rend - last);
        if (is_cache_shared_by_pool(last->cores, pool_cores))
        {
            return {level, last->size};
        }

        // the largest cache below that level that a core has to itself
        auto const own = std::find_if(
            last + 1, rend, [](hpx::threads::cache_info const& cache) {
                return cache.size != 0 && cache.cores == 1;
            });
        if (own == rend)
        {
            return {};
        }
        return {level, own->size};
    }

    // The rates by footprint, by ascending max_footprint (at most eight are
    // kept); empty, copy_bytes_per_ns is the rate for every footprint. The
    // runtime sets them at startup from the last cache level of the topology
    // for the loops get_cache_rate_level gives it, with that level's entries
    // (hpx.task_size_chunk_size.copy_bytes_per_ns_l<level> and
    // in_place_bytes_per_ns_l<level>, l3 on most machines), and from _memory.
    // A rate of 0 is taken as 1.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_memory_rates(
        std::vector<memory_rate> const& rates) noexcept;

    // Last-level cache size in bytes detected at startup (0 if unknown).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_last_level_cache_size(
        std::size_t bytes) noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::size_t
    get_last_level_cache_size() noexcept;

    // The rate at which a core copies the data of a loop of the given
    // footprint (the bytes all its iterations read and write), in bytes per
    // nanosecond: that of the first of the memory rates the footprint fits,
    // else copy_bytes_per_ns.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::size_t get_copy_bytes_per_ns(
        std::size_t footprint) noexcept;

    // The rate at which a core changes the data of a loop of the given
    // footprint in place (the bytes all its iterations touch), in bytes per
    // nanosecond: the in-place rate of the first of the memory rates the
    // footprint fits (its copy rate if it has none), else copy_bytes_per_ns.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::size_t get_in_place_bytes_per_ns(
        std::size_t footprint) noexcept;

    // The minimal time of an iteration that calls a function on the elements
    // it reads and writes, whatever its bytes take to move
    // (hpx.task_size_chunk_size.min_iteration_time_ps); zero, the time of an
    // iteration is that of its bytes.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::chrono::nanoseconds::rep
    get_min_iteration_time_ps() noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_min_iteration_time_ps(
        std::chrono::nanoseconds::rep ps) noexcept;

    // The minimal time of an iteration that calls a function on its
    // elements (see get_min_iteration_time_ps).
    HPX_CXX_CORE_EXPORT [[nodiscard]] inline hpx::chrono::picoseconds
    get_min_iteration_time() noexcept
    {
        return hpx::chrono::picoseconds(get_min_iteration_time_ps());
    }

    // The rate at which a core moves the data of a loop of count iterations
    // that each move bytes and touch footprint of them (zero if all), in
    // bytes per nanosecond: that of the cache the whole loop's data fits (or
    // of memory), whatever cores it runs on, since a core's share of the
    // data is in its own caches only if it touched it last, which the loop
    // doesn't know. A loop that writes the elements it reads touches fewer
    // bytes than it moves (a footprint below its bytes): its footprint picks
    // the rate, the one at which a core changes data in place.
    HPX_CXX_CORE_EXPORT [[nodiscard]] inline std::size_t get_loop_bytes_per_ns(
        std::size_t const count, std::size_t const bytes,
        std::size_t const footprint) noexcept
    {
        return footprint != 0 && footprint < bytes ?
            get_in_place_bytes_per_ns(count * footprint) :
            get_copy_bytes_per_ns(count * (footprint != 0 ? footprint : bytes));
    }

    // The time a core takes to move the given bytes at the given rate in
    // bytes per nanosecond: a rate counts the bytes a core copies, each read
    // and written, so moving twice that many bytes takes a nanosecond
    // (copying a double, 16 bytes, takes 0.5 ns at 16 bytes per ns). Rounded
    // to the nearest picosecond; a rate of 0 is taken as 1.
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr hpx::chrono::picoseconds
    time_of_bytes(std::size_t const bytes, std::size_t const rate) noexcept
    {
        std::size_t const r = rate == 0 ? 1 : rate;
        return hpx::chrono::picoseconds(
            static_cast<hpx::chrono::picoseconds::rep>(
                (bytes * 1000 + r) / (2 * r)));
    }

    // The time of an iteration whose bytes take of_bytes (see time_of_bytes)
    // and that calls a function on them: factor times the larger of of_bytes
    // and floor, the minimal time of such an iteration, rounded to the
    // nearest picosecond; of_bytes alone for a factor of zero or less (bytes
    // moved without calling a function). At least operations, the time of
    // the iteration's operations (see task_size_and_time::operations).
    HPX_CXX_CORE_EXPORT [[nodiscard]] constexpr hpx::chrono::picoseconds
    iteration_time(hpx::chrono::picoseconds const of_bytes, float const factor,
        hpx::chrono::picoseconds const floor,
        hpx::chrono::picoseconds const operations = hpx::chrono::picoseconds(
            0)) noexcept
    {
        if (factor <= 0)
        {
            return (std::max) (of_bytes, operations);
        }
        std::chrono::duration<double, std::pico> const scaled =
            static_cast<double>(factor) * (std::max) (of_bytes, floor);
        return (std::max) (std::chrono::round<hpx::chrono::picoseconds>(scaled),
            operations);
    }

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

    // What a task that waits for another one costs beyond its work: the
    // time from the other task finishing to this one running, on a worker
    // that is idle until then
    // (hpx.task_size_chunk_size.continuation_cost_ns). A value of zero
    // stands for the default compiled into the library, which is returned
    // then (that of the fork-join executors, see
    // get_default_continuation_cost).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::chrono::nanoseconds
    get_continuation_cost() noexcept;

    // The cost of a continuation of an executor without a value of its own
    // ("parallel", "fork_join", "suspending_fork_join", as in the
    // configuration): the configured global value, else the default
    // compiled into the library for the executor's kind. A parallel_executor
    // wakes another worker for a continuation, the fork-join executors run
    // it on the finishing thread; other executors get the fork-join
    // executors' default.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::chrono::nanoseconds
    get_default_continuation_cost(std::string_view executor) noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_continuation_cost(
        std::chrono::nanoseconds cost) noexcept;

    // Restore the defaults compiled into the library, without any memory
    // rates and minimal run times for single executors.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void
    reset_task_size_chunk_size_defaults() noexcept;

    // A breakpoint of a table of the cores a loop gets by its work (its run
    // time on one core): from work_ps picoseconds on, the loop gets cores
    // cores, up to the next breakpoint (see get_cores_by_work).
    HPX_CXX_CORE_EXPORT struct cores_by_work_entry
    {
        double work_ps;
        std::size_t cores;
    };

    // The values configured for one executor with
    // hpx.task_size_chunk_size.<executor>.min_chunk_time_us, .core_cost_ns,
    // .start_cost_ns, .continuation_cost_ns and .cores_by_work_us (pool_size
    // 0, for every number of worker threads), for one number of its worker
    // threads with hpx.task_size_chunk_size.<executor>.<pool_size>, or for
    // pools of one composition with
    // hpx.task_size_chunk_size.<executor>.<composition> (see
    // composition_name; pool_size is then the number of its worker threads);
    // a negative value is not configured.
    HPX_CXX_CORE_EXPORT struct executor_min_chunk_time
    {
        std::string executor;
        std::size_t pool_size;
        std::chrono::nanoseconds min_chunk_time = std::chrono::nanoseconds(-1);
        std::chrono::nanoseconds core_cost = std::chrono::nanoseconds(-1);
        std::chrono::nanoseconds start_cost = std::chrono::nanoseconds(-1);

        // the number of worker threads per kind of core, by kind, if the
        // values are for pools of that composition, else empty
        std::vector<std::size_t> composition = {};

        std::chrono::nanoseconds continuation_cost =
            std::chrono::nanoseconds(-1);

        // the cores by the loop's work, in increasing work, empty if not
        // configured
        std::vector<cores_by_work_entry> cores_by_work = {};
    };

    // The largest work of a breakpoint of a table of the cores by work, in
    // microseconds (one second).
    HPX_CXX_CORE_EXPORT inline constexpr double max_cores_by_work_us = 1e6;

    // The table of the given text: "<work in us>:<cores>" breakpoints
    // separated by commas, in strictly increasing work, each work from 0 to
    // max_cores_by_work_us and each number of cores above 0, surrounding
    // blanks ignored.
    // The work is taken in whole picoseconds, the unit of a loop's work, so
    // two breakpoints less than a picosecond apart are not increasing. Empty
    // if the text is not such a table.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<cores_by_work_entry>
    parse_cores_by_work(std::string_view text);

    // The composition of a pool: the number of its worker threads on cores
    // of each kind (topology::get_core_kind), by kind, up to the last kind
    // it has worker threads of. Its name, as a configuration section, lists
    // <number>k<kind> for each kind with worker threads, joined by '_': for
    // instance 5k0_5k1 for 5 worker threads on cores of kind 0 and 5 on
    // cores of kind 1, or 10k1 for 10 on cores of kind 1.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string composition_name(
        std::vector<std::size_t> const& composition);

    // The composition of the given name, or an empty one if the name isn't
    // one (no kind more than once, every number above 0).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::size_t>
    parse_composition(std::string_view name);

    // The composition of the pool of the given processing units, given the
    // kind of core of each processing unit (see set_core_kinds; a
    // processing unit without one is of kind 0).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::size_t>
    get_pool_composition(hpx::threads::mask_cref_type pus);

    // Replace the kind of core of each processing unit, by its number. Not
    // thread safe: the runtime calls it at startup, if values for pools of
    // a composition are configured.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_core_kinds(
        std::vector<std::size_t> kinds);

    // Whether values for pools of a composition are configured.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool
    has_executor_compositions() noexcept;

    // What running a loop on more than one core costs on an executor: the
    // minimal run time of a chunk, what each core costs, what starting the
    // cores costs, zero if not known, and what a task that waits for
    // another one costs (see get_continuation_cost). They are asked for
    // together.
    HPX_CXX_CORE_EXPORT struct chunking_costs
    {
        std::chrono::nanoseconds min_chunk_time;
        std::chrono::nanoseconds core_cost;
        std::chrono::nanoseconds start_cost;
        std::chrono::nanoseconds continuation_cost =
            std::chrono::nanoseconds(0);

        // the table of the cores by the loop's work configured for the
        // executor (see get_cores_by_work), null if none is; it lives as
        // long as the configured values
        std::vector<cores_by_work_entry> const* cores_by_work = nullptr;
    };

    // The cores a loop of the given work (its run time on one core, in
    // picoseconds) gets by the table of the given costs: those of the last
    // breakpoint at or below the work, one below the first; 0 if there is
    // no table. In place of the cores computed from the costs (see
    // task_size_chunk_size::processing_units_count).
    HPX_CXX_CORE_EXPORT inline std::size_t get_cores_by_work(
        chunking_costs const& costs, double const work_ps) noexcept
    {
        if (costs.cores_by_work == nullptr)
        {
            return 0;
        }
        std::size_t cores = 1;
        for (cores_by_work_entry const& entry : *costs.cores_by_work)
        {
            if (work_ps < entry.work_ps)
            {
                break;
            }
            cores = entry.cores;
        }
        return cores;
    }

    // The costs without the values of an executor: the global ones.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_costs
    get_default_chunking_costs() noexcept;

    // The compiled-in defaults of an executor's kind (named as in
    // hpx.task_size_chunk_size.<executor>), which it takes in place of the
    // global defaults while none of its values is configured: those of the
    // parallel_executor and of the suspending fork-join executors. Zero for
    // the other kinds, for the parallel_executor's minimal run time of a
    // chunk and for the continuation cost (the global defaults apply).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_costs
    get_kind_default_chunking_costs(std::string_view executor) noexcept;

    // The defaults of a kind of executor outside HPX's core library (a
    // module's), named as in hpx.task_size_chunk_size.<executor>, which
    // get_executor_chunking_costs gives for the values that aren't
    // configured for it. A minimal run time of a chunk of zero is the global
    // one, a continuation cost of zero the global one.
    //
    // The defaults of a host executor (device false) apply as those of HPX's
    // own kinds: as a set, only while none of the minimal run time, the cost
    // of a core and the start cost is configured for the executor, and a
    // configured global value replaces each of them. The global values are
    // the host's: for an executor that runs its chunks on a device (an
    // accelerator), they don't apply, and each value that isn't configured
    // for the executor is its kind's default (a minimal run time of zero is
    // the one compiled into the library).
    HPX_CXX_CORE_EXPORT struct executor_kind_defaults
    {
        std::string_view executor;
        std::chrono::nanoseconds min_chunk_time{0};
        std::chrono::nanoseconds start_cost{0};
        std::chrono::nanoseconds core_cost{0};
        std::chrono::nanoseconds continuation_cost{0};
        bool device = false;
    };

    // The number of kinds register_executor_kind_defaults takes.
    HPX_CXX_CORE_EXPORT inline constexpr std::size_t max_registered_kinds = 8;

    // Register the defaults of a kind of executor (the name is copied, at
    // most 32 characters), once: false if its name is empty or too long,
    // that of one of HPX's executors or of a kind already registered, if a
    // value is negative or max_registered_kinds kinds are registered. Thread
    // safe, and safe before the runtime starts (from a static initializer),
    // but not while the runtime reads the configuration at startup (see
    // set_executor_min_chunk_times). The defaults stay registered when the
    // configured values are reset (reset_task_size_chunk_size_defaults).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool register_executor_kind_defaults(
        executor_kind_defaults const& defaults) noexcept;

    // The smallest of the costs an executor of HPX whose costs are the
    // configured ones (see has_configured_chunking_costs_v) may get, from
    // which task_size_chunk_size tells that a loop runs on one core without
    // asking the executor for its costs: the smallest start cost and minimal
    // run time of a chunk, the smallest cost of a core above zero (zero if
    // there is none), whether a cost of a core of zero is among them, and
    // the run time of a loop on one core (in picoseconds) below which it
    // runs on one core with them for a task_size_chunk_size without a
    // minimal run time of a chunk and a number of chunks per core of its
    // own. They are those of the values configured for the executor, for
    // any number of worker threads or composition, and of the defaults
    // unless a value for all numbers of worker threads replaces them, and
    // are computed whenever the costs are set. With tables of the cores by
    // work (see get_cores_by_work), also the smallest work from which one of
    // them gives a loop more than one core, the largest double if none
    // does.
    HPX_CXX_CORE_EXPORT struct chunking_cost_bounds
    {
        std::chrono::nanoseconds min_chunk_time;
        std::chrono::nanoseconds core_cost;
        std::chrono::nanoseconds start_cost;
        bool without_core_cost;
        double single_core_work;
        double cores_by_work_from = (std::numeric_limits<double>::max)();
    };

    // Those executors, by the names their values are configured under:
    // parallel_executor, fork_join_executor and the suspending fork-join
    // executors.
    HPX_CXX_CORE_EXPORT enum class chunking_cost_executor : std::uint8_t {
        parallel = 0,
        fork_join = 1,
        suspending_fork_join = 2
    };

    HPX_CXX_CORE_EXPORT inline constexpr std::size_t
        num_chunking_cost_executors = 3;

    // The bounds of one of them.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_cost_bounds
    get_chunking_cost_bounds(chunking_cost_executor executor) noexcept;

    // The bounds of an executor that may run a loop with the costs of
    // either of two (the shared suspending fork-join executor, whose loops
    // run through its parallel_executor while its shared instance is busy).
    HPX_CXX_CORE_EXPORT constexpr chunking_cost_bounds min_chunking_cost_bounds(
        chunking_cost_bounds const& lhs,
        chunking_cost_bounds const& rhs) noexcept
    {
        auto const core_cost = [&] {
            if (lhs.core_cost.count() <= 0)
                return rhs.core_cost;
            if (rhs.core_cost.count() <= 0)
                return lhs.core_cost;
            return (std::min) (lhs.core_cost, rhs.core_cost);
        }();
        return {(std::min) (lhs.min_chunk_time, rhs.min_chunk_time), core_cost,
            (std::min) (lhs.start_cost, rhs.start_cost),
            lhs.without_core_cost || rhs.without_core_cost,
            (std::min) (lhs.single_core_work, rhs.single_core_work),
            (std::min) (lhs.cores_by_work_from, rhs.cores_by_work_from)};
    }

    // The costs configured for the executor with the given name and number
    // of worker threads, each from the entry for that number if it has one,
    // else from the one for all numbers, else the default.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_costs
    get_executor_chunking_costs(
        std::string_view executor, std::size_t pool_size) noexcept;

    // The costs configured for the executor with the given name whose pool
    // has the given processing units, each from the entry for the pool's
    // composition if there is one, else as above for their number.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_costs
    get_executor_chunking_costs(
        std::string_view executor, hpx::threads::mask_cref_type pus) noexcept;

    // The costs of an executor, and whether they are complete: not if they
    // had to fall back to those of the number of worker threads because the
    // pool's composition couldn't be built (no memory), so that a cache
    // doesn't keep them and the next lookup tries again (see
    // chunking_costs_cache).
    HPX_CXX_CORE_EXPORT struct chunking_costs_lookup
    {
        chunking_costs costs;
        bool complete = true;
    };

    // The costs of get_executor_chunking_costs for the given processing
    // units, and whether they are complete.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_costs_lookup
    lookup_executor_chunking_costs(
        std::string_view executor, hpx::threads::mask_cref_type pus) noexcept;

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
