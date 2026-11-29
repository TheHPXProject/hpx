//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/execution/detail/task_size_chunk_size_defaults.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::execution::experimental::detail {

    namespace {

        // Chosen with the sweep in
        // libs/core/algorithms/tests/performance/task_size_chunk_size_sweep.cpp
        // 2.5 us and 8 chunks per core
        constexpr std::chrono::nanoseconds default_min_chunk_time(2500);
        constexpr std::size_t default_chunks_per_core = 8;

        // About the rate at which a core copies data that is not in its
        // caches (cached data is copied faster).
        constexpr std::size_t default_copy_bytes_per_ns = 16;

        // the minimal run time of a chunk in nanoseconds
        std::atomic<std::chrono::nanoseconds::rep> min_chunk_time(
            default_min_chunk_time.count());
        std::atomic<std::size_t> chunks_per_core(default_chunks_per_core);
        std::atomic<std::size_t> copy_bytes_per_ns(default_copy_bytes_per_ns);

        // the minimal time of an iteration in picoseconds, the cost of a
        // core and that of starting the cores in nanoseconds, zero by
        // default (not used)
        std::atomic<std::chrono::nanoseconds::rep> min_iteration_time_ps(0);
        std::atomic<std::chrono::nanoseconds::rep> core_cost_ns(0);
        std::atomic<std::chrono::nanoseconds::rep> start_cost_ns(0);

        // the memory rates (set_memory_rates): the rows first, then their
        // number, which a reader loads first
        constexpr std::size_t max_memory_rates = 8;
        std::atomic<std::size_t> memory_rate_limits[max_memory_rates] = {};
        std::atomic<std::size_t> memory_rate_values[max_memory_rates] = {};
        std::atomic<std::size_t> memory_rate_count(0);

        // the values configured for single executors, written at startup
        // only
        std::vector<executor_min_chunk_time>& executor_min_chunk_times()
        {
            static std::vector<executor_min_chunk_time> times;
            return times;
        }
    }    // namespace

    task_size_chunk_size_defaults get_task_size_chunk_size_defaults() noexcept
    {
        return {std::chrono::nanoseconds(
                    min_chunk_time.load(std::memory_order_relaxed)),
            chunks_per_core.load(std::memory_order_relaxed),
            copy_bytes_per_ns.load(std::memory_order_relaxed)};
    }

    void set_task_size_chunk_size_defaults(
        task_size_chunk_size_defaults const& defaults) noexcept
    {
        min_chunk_time.store(
            defaults.min_chunk_time.count(), std::memory_order_relaxed);
        chunks_per_core.store(
            defaults.chunks_per_core == 0 ? 1 : defaults.chunks_per_core,
            std::memory_order_relaxed);
        copy_bytes_per_ns.store(
            defaults.copy_bytes_per_ns == 0 ? 1 : defaults.copy_bytes_per_ns,
            std::memory_order_relaxed);
    }

    std::chrono::nanoseconds::rep get_min_iteration_time_ps() noexcept
    {
        return min_iteration_time_ps.load(std::memory_order_relaxed);
    }

    void set_min_iteration_time_ps(
        std::chrono::nanoseconds::rep const ps) noexcept
    {
        min_iteration_time_ps.store(ps < 0 ? 0 : ps, std::memory_order_relaxed);
    }

    std::chrono::nanoseconds get_core_cost() noexcept
    {
        return std::chrono::nanoseconds(
            core_cost_ns.load(std::memory_order_relaxed));
    }

    void set_core_cost(std::chrono::nanoseconds const cost) noexcept
    {
        core_cost_ns.store(
            cost.count() < 0 ? 0 : cost.count(), std::memory_order_relaxed);
    }

    std::chrono::nanoseconds get_start_cost() noexcept
    {
        return std::chrono::nanoseconds(
            start_cost_ns.load(std::memory_order_relaxed));
    }

    void set_start_cost(std::chrono::nanoseconds const cost) noexcept
    {
        start_cost_ns.store(
            cost.count() < 0 ? 0 : cost.count(), std::memory_order_relaxed);
    }

    void set_memory_rates(std::vector<memory_rate> const& rates) noexcept
    {
        std::size_t const count = (std::min) (rates.size(), max_memory_rates);
        memory_rate_count.store(0, std::memory_order_release);
        for (std::size_t i = 0; i != count; ++i)
        {
            memory_rate_limits[i].store(
                rates[i].bytes_per_core, std::memory_order_relaxed);
            memory_rate_values[i].store(
                rates[i].bytes_per_ns == 0 ? 1 : rates[i].bytes_per_ns,
                std::memory_order_relaxed);
        }
        memory_rate_count.store(count, std::memory_order_release);
    }

    std::size_t get_copy_bytes_per_ns(
        std::size_t const footprint_per_core) noexcept
    {
        std::size_t const count =
            memory_rate_count.load(std::memory_order_acquire);
        for (std::size_t i = 0; i != count; ++i)
        {
            if (footprint_per_core <=
                memory_rate_limits[i].load(std::memory_order_relaxed))
            {
                return memory_rate_values[i].load(std::memory_order_relaxed);
            }
        }
        return copy_bytes_per_ns.load(std::memory_order_relaxed);
    }

    void reset_task_size_chunk_size_defaults() noexcept
    {
        set_task_size_chunk_size_defaults({default_min_chunk_time,
            default_chunks_per_core, default_copy_bytes_per_ns});
        set_memory_rates({});
        set_min_iteration_time_ps(0);
        set_core_cost(std::chrono::nanoseconds(0));
        set_start_cost(std::chrono::nanoseconds(0));
        executor_min_chunk_times().clear();
    }

    namespace {

        // the value of the given member configured for the executor and the
        // number of its worker threads, else for all numbers, else the
        // given default
        std::chrono::nanoseconds get_executor_value(
            std::string_view const executor, std::size_t const pool_size,
            std::chrono::nanoseconds executor_min_chunk_time::* const member,
            std::chrono::nanoseconds result) noexcept
        {
            for (auto const& entry : executor_min_chunk_times())
            {
                if (entry.executor != executor || (entry.*member).count() < 0)
                {
                    continue;
                }
                if (entry.pool_size == pool_size)
                {
                    return entry.*member;
                }
                if (entry.pool_size == 0)
                {
                    result = entry.*member;
                }
            }
            return result;
        }
    }    // namespace

    std::chrono::nanoseconds get_executor_min_chunk_time(
        std::string_view const executor, std::size_t const pool_size) noexcept
    {
        return get_executor_value(executor, pool_size,
            &executor_min_chunk_time::min_chunk_time,
            std::chrono::nanoseconds(
                min_chunk_time.load(std::memory_order_relaxed)));
    }

    chunking_costs get_default_chunking_costs() noexcept
    {
        return {std::chrono::nanoseconds(
                    min_chunk_time.load(std::memory_order_relaxed)),
            get_core_cost(), get_start_cost()};
    }

    chunking_costs get_executor_chunking_costs(
        std::string_view const executor, std::size_t const pool_size) noexcept
    {
        return {get_executor_min_chunk_time(executor, pool_size),
            get_executor_value(executor, pool_size,
                &executor_min_chunk_time::core_cost, get_core_cost()),
            get_executor_value(executor, pool_size,
                &executor_min_chunk_time::start_cost, get_start_cost())};
    }

    void set_executor_min_chunk_times(
        std::vector<executor_min_chunk_time> times)
    {
        executor_min_chunk_times() = HPX_MOVE(times);
    }
}    // namespace hpx::execution::experimental::detail
