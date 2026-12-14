//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file get_chunking_costs.hpp
/// \page hpx::execution::experimental::get_chunking_costs
/// \headerfile hpx/execution.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/execution/detail/task_size_chunk_size_defaults.hpp>
#include <hpx/modules/async_base.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <type_traits>
#endif

namespace hpx::execution::experimental {

    /// What running a loop on more than one core costs on an executor: the
    /// minimal run time of a chunk (\a min_chunk_time), what each core costs
    /// (\a core_cost), what starting the cores costs (\a start_cost) and
    /// what a task that waits for another one costs (\a continuation_cost:
    /// the time from the other task finishing to this one running on a
    /// worker that is idle until then), zero if not known. They are asked
    /// for together.
    HPX_CXX_CORE_EXPORT using chunking_costs = detail::chunking_costs;

    /// What running a loop on more than one core costs on the executor: the
    /// defaults of \a task_size_chunk_size (see
    /// \a hpx.task_size_chunk_size.min_chunk_time_us,
    /// \a hpx.task_size_chunk_size.core_cost_ns,
    /// \a hpx.task_size_chunk_size.start_cost_ns and
    /// \a hpx.task_size_chunk_size.continuation_cost_ns) unless the executor
    /// asks for others. \a task_size_chunk_size uses the executor's minimal
    /// run time
    /// of a chunk unless one was given to the \a task_size_chunk_size
    /// object: an executor that starts a chunk with less overhead than
    /// \a parallel_executor (a task and a future for each chunk) can run
    /// smaller chunks. It runs a loop on the calling thread if
    /// its run time on one core is shorter than the start cost, and else on
    /// as many cores as the square root of that run time over the cost of a
    /// core, if that is not zero. \a task_size_chunk_size doesn't use the
    /// cost of a continuation: an algorithm that runs a chain of tasks, each
    /// started by the end of the one before it, compares the chain's length
    /// times that cost with the time it saves by running on more cores.
    ///
    /// The executors of HPX return the values configured with
    /// \a hpx.task_size_chunk_size.\<executor\>.\<pool size\>.min_chunk_time_us
    /// (in microseconds), \a core_cost_ns, \a start_cost_ns and
    /// \a continuation_cost_ns (in nanoseconds), each else with the same
    /// entry of
    /// \a hpx.task_size_chunk_size.\<executor\>, where \a \<executor\> is the
    /// name of the executor (\a parallel for \a parallel_executor,
    /// \a fork_join for \a fork_join_executor, \a suspending_fork_join for
    /// both suspending fork-join executors) and \a \<pool size\> the number of
    /// worker threads it runs on; a
    /// \a shared_suspending_fork_join_executor whose shared instance runs a
    /// region returns the values of the \a parallel_executor it runs its
    /// loops through then. If neither is configured, they return the
    /// defaults; for the cost of a continuation that is a default per kind
    /// of executor compiled into the library (one for \a parallel_executor,
    /// which wakes another worker for a continuation, one for the fork-join
    /// executors, which run it on the thread that finished the task before
    /// it), unless \a hpx.task_size_chunk_size.continuation_cost_ns is
    /// configured. For example:
    ///
    /// \code
    ///     [hpx.task_size_chunk_size.fork_join]
    ///     min_chunk_time_us = 0.5
    ///
    ///     [hpx.task_size_chunk_size.parallel.32]
    ///     core_cost_ns = 250
    ///     start_cost_ns = 20000
    ///     continuation_cost_ns = 3000
    /// \endcode
    ///
    /// It never throws: an executor answers it with a query that is
    /// declared \a noexcept.
    HPX_CXX_CORE_EXPORT inline constexpr struct get_chunking_costs_t final
    {
        template <typename Executor>
        HPX_FORCEINLINE chunking_costs operator()(
            Executor const& exec) const noexcept
        {
            if constexpr (hpx::execution::experimental::has_query_v<
                              Executor const&, get_chunking_costs_t>)
            {
                static_assert(noexcept(exec.query(get_chunking_costs_t{})),
                    "the get_chunking_costs query of an executor must be "
                    "noexcept");
                return exec.query(get_chunking_costs_t{});
            }
            else
            {
                return detail::get_default_chunking_costs();
            }
        }
    } get_chunking_costs{};

    /// \cond NOINTERNAL
    namespace detail {

        // The query for the smallest of the chunking costs an executor may
        // get (see get_chunking_cost_bounds).
        HPX_CXX_CORE_EXPORT struct get_chunking_cost_bounds_t final
        {
        };

        // Whether the chunking costs of the executor are configured ones
        // (see get_executor_chunking_costs) or the defaults, and the number
        // of cores it runs a loop on is the one the parameters object gives
        // (processing_units_count), which then can tell from the smallest
        // of the costs it may get alone that a loop runs on one core. The
        // executors of HPX that are such answer get_chunking_cost_bounds_t
        // with those.
        HPX_CXX_CORE_EXPORT template <typename Executor>
        inline constexpr bool has_configured_chunking_costs_v =
            requires(std::decay_t<Executor> const& exec) {
                {
                    exec.query(get_chunking_cost_bounds_t{})
                } -> std::same_as<chunking_cost_bounds>;
            };

        // The smallest of the chunking costs such an executor may get.
        template <typename Executor>
            requires(has_configured_chunking_costs_v<Executor>)
        chunking_cost_bounds get_chunking_cost_bounds(
            Executor const& exec) noexcept
        {
            return exec.query(get_chunking_cost_bounds_t{});
        }
    }    // namespace detail
    /// \endcond
}    // namespace hpx::execution::experimental
