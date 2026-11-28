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

namespace hpx::execution::experimental {

    /// What running a loop on more than one core costs on an executor: what
    /// each core costs (\a core_cost) and what starting the cores costs
    /// (\a start_cost), zero if not known.
    HPX_CXX_CORE_EXPORT using chunking_costs = detail::chunking_costs;

    /// \cond NOINTERNAL
    namespace detail {

        HPX_CXX_CORE_EXPORT struct get_chunking_costs_fallback
        {
            template <typename Target, typename... Args>
            HPX_FORCEINLINE chunking_costs operator()(
                Target&&, Args&&...) const noexcept
            {
                return {get_core_cost(), get_start_cost()};
            }
        };
    }    // namespace detail
    /// \endcond

    /// What running a loop on more than one core costs on the executor: the
    /// defaults of \a task_size_chunk_size (see
    /// \a hpx.task_size_chunk_size.core_cost_ns and
    /// \a hpx.task_size_chunk_size.start_cost_ns) unless the executor asks for
    /// others. \a task_size_chunk_size runs a loop on the calling thread if
    /// its run time on one core is shorter than the start cost, and else on
    /// as many cores as the square root of that run time over the cost of a
    /// core, if that is not zero.
    ///
    /// The executors of HPX return the values configured with
    /// \a hpx.task_size_chunk_size.<executor>.<pool size>.core_cost_ns and
    /// \a start_cost_ns, or else with
    /// \a hpx.task_size_chunk_size.<executor>.core_cost_ns and
    /// \a start_cost_ns (in nanoseconds), with the names of
    /// \a get_min_chunk_time. If neither is configured, they return the
    /// defaults:
    ///
    /// \code
    ///     [hpx.task_size_chunk_size.parallel.32]
    ///     core_cost_ns = 250
    ///     start_cost_ns = 20000
    /// \endcode
    ///
    HPX_CXX_CORE_EXPORT inline constexpr struct get_chunking_costs_t final
      : hpx::execution::experimental::detail::query_first_tag_fallback<
            get_chunking_costs_t, detail::get_chunking_costs_fallback>
    {
        constexpr get_chunking_costs_t() = default;
    } get_chunking_costs{};
}    // namespace hpx::execution::experimental
