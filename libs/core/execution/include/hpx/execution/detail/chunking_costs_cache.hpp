//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/execution/detail/task_size_chunk_size_defaults.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <chrono>
#include <optional>
#include <type_traits>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::execution::experimental::detail {

    /// \cond NOINTERNAL
    // The costs that compute gives, whether it returns them or a
    // chunking_costs_lookup (for callers that don't cache them).
    HPX_CXX_CORE_EXPORT template <typename F>
    chunking_costs compute_chunking_costs(F&& compute)
    {
        using result_type = std::decay_t<std::invoke_result_t<F&&>>;
        if constexpr (std::is_same_v<result_type, chunking_costs_lookup>)
        {
            return HPX_FORWARD(F, compute)().costs;
        }
        else
        {
            return HPX_FORWARD(F, compute)();
        }
    }

    // A number that changes whenever one of the values an executor's costs
    // come from changes (see chunking_costs_cache).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::uint64_t
    get_chunking_costs_generation() noexcept;

    // The costs of an executor, kept until the values they come from change
    // (see get_chunking_costs_generation), so that a loop asks for them
    // without looking them up: that touches the configured values of all
    // executors, and an executor's processing units, in a dozen cache lines
    // (about 0.35 us per loop when they aren't in the caches). Stored with
    // a key that tells what they are for (the processing units of an
    // executor of a pool, for instance), and read without a lock (a
    // sequence lock over atomics): a reader that meets a writer computes the
    // costs itself, as one that finds none cached or those of another key.
    HPX_CXX_CORE_EXPORT class chunking_costs_cache
    {
        using rep = std::chrono::nanoseconds::rep;

    public:
        chunking_costs_cache() = default;

        chunking_costs_cache(chunking_costs_cache const&) = delete;
        chunking_costs_cache(chunking_costs_cache&&) = delete;
        chunking_costs_cache& operator=(chunking_costs_cache const&) = delete;
        chunking_costs_cache& operator=(chunking_costs_cache&&) = delete;

        // The costs cached for key with the current values, else those that
        // compute gives, which are then cached (unless another thread is
        // storing costs at the same time). compute returns the costs, or a
        // chunking_costs_lookup whose costs are cached only if complete.
        template <typename F>
        chunking_costs get(std::uint64_t const key, F&& compute) const
        {
            std::uint64_t const generation = get_chunking_costs_generation();

            std::uint64_t const sequence =
                sequence_.load(std::memory_order_acquire);
            if ((sequence & 1) == 0)
            {
                chunking_costs const costs{
                    std::chrono::nanoseconds(
                        min_chunk_time_.load(std::memory_order_relaxed)),
                    std::chrono::nanoseconds(
                        core_cost_.load(std::memory_order_relaxed)),
                    std::chrono::nanoseconds(
                        start_cost_.load(std::memory_order_relaxed)),
                    std::chrono::nanoseconds(
                        continuation_cost_.load(std::memory_order_relaxed)),
                    cores_by_work_.load(std::memory_order_relaxed)};
                bool const valid =
                    generation_.load(std::memory_order_relaxed) == generation &&
                    key_.load(std::memory_order_relaxed) == key;
                hpx::atomic_thread_fence(std::memory_order_acquire);
                if (valid &&
                    sequence_.load(std::memory_order_relaxed) == sequence)
                {
                    return costs;
                }
            }

            chunking_costs costs;
            using result_type = std::decay_t<std::invoke_result_t<F&&>>;
            if constexpr (std::is_same_v<result_type, chunking_costs_lookup>)
            {
                chunking_costs_lookup const lookup = HPX_FORWARD(F, compute)();
                if (!lookup.complete)
                {
                    return lookup.costs;
                }
                costs = lookup.costs;
            }
            else
            {
                costs = HPX_FORWARD(F, compute)();
            }

            // store them, unless another thread is storing
            std::uint64_t expected = sequence;
            if ((sequence & 1) == 0 &&
                sequence_.compare_exchange_strong(expected, sequence + 1,
                    std::memory_order_relaxed, std::memory_order_relaxed))
            {
                hpx::atomic_thread_fence(std::memory_order_release);
                min_chunk_time_.store(
                    costs.min_chunk_time.count(), std::memory_order_relaxed);
                core_cost_.store(
                    costs.core_cost.count(), std::memory_order_relaxed);
                start_cost_.store(
                    costs.start_cost.count(), std::memory_order_relaxed);
                continuation_cost_.store(
                    costs.continuation_cost.count(), std::memory_order_relaxed);
                cores_by_work_.store(
                    costs.cores_by_work, std::memory_order_relaxed);
                generation_.store(generation, std::memory_order_relaxed);
                key_.store(key, std::memory_order_relaxed);
                sequence_.store(sequence + 2, std::memory_order_release);
            }
            return costs;
        }

    private:
        // odd while costs are stored; the generation 0 is none
        mutable std::atomic<std::uint64_t> sequence_{0};
        mutable std::atomic<std::uint64_t> generation_{0};
        mutable std::atomic<std::uint64_t> key_{0};
        mutable std::atomic<rep> min_chunk_time_{0};
        mutable std::atomic<rep> core_cost_{0};
        mutable std::atomic<rep> start_cost_{0};
        mutable std::atomic<rep> continuation_cost_{0};
        // the table of the cores by work, which lives as long as the
        // configured values it belongs to (a change of them is a new
        // generation)
        mutable std::atomic<std::vector<cores_by_work_entry> const*>
            cores_by_work_{nullptr};
    };

    // The number of caches of the costs of the parallel_executors: those of
    // the pools whose index differs by a multiple of it share one.
    HPX_CXX_CORE_EXPORT inline constexpr std::size_t
        num_pool_chunking_costs_caches = 16;

    // The layout of the key of a parallel_executor's costs in the cache of
    // its pool (see get_pool_chunking_costs_cache): each field in its own
    // bits, from the lowest. Costs whose fields don't fit aren't cached.
    HPX_CXX_CORE_EXPORT struct pool_chunking_costs_key
    {
        // the number of cores of the executor
        static constexpr unsigned cores_shift = 0;
        // the active worker threads of the pool (with compositions only)
        static constexpr unsigned available_shift = 16;
        // the first core of the executor (with compositions only)
        static constexpr unsigned first_shift = 32;
        // whether values for compositions are configured
        static constexpr unsigned compositions_shift = 48;
        // the index of the pool divided by num_pool_chunking_costs_caches
        static constexpr unsigned pool_tag_shift = 49;

        // the largest value of the cores, available and first fields
        static constexpr std::uint64_t field_max =
            (std::uint64_t(1) << (available_shift - cores_shift)) - 1;
        // the largest value of the pool_tag field
        static constexpr std::uint64_t pool_tag_max =
            (std::uint64_t(1) << (64 - pool_tag_shift)) - 1;

        static_assert(
            first_shift - available_shift == available_shift - cores_shift &&
            compositions_shift - first_shift == available_shift - cores_shift &&
            pool_tag_shift == compositions_shift + 1);

        // The key of the given fields, none if one doesn't fit.
        [[nodiscard]] static constexpr std::optional<std::uint64_t> make(
            std::size_t const pool_tag, bool const compositions,
            std::size_t const first, std::size_t const available,
            std::size_t const num_cores) noexcept
        {
            if (num_cores > field_max || first > field_max ||
                available > field_max || pool_tag > pool_tag_max)
            {
                return std::nullopt;
            }
            return (static_cast<std::uint64_t>(pool_tag) << pool_tag_shift) |
                (static_cast<std::uint64_t>(compositions)
                    << compositions_shift) |
                (static_cast<std::uint64_t>(first) << first_shift) |
                (static_cast<std::uint64_t>(available) << available_shift) |
                (static_cast<std::uint64_t>(num_cores) << cores_shift);
        }
    };

    // The cache of the costs of the parallel_executors of the pool with the
    // given index (see thread_pool_base::get_pool_index), shared by those
    // with the same processing units (in the key).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT chunking_costs_cache const&
    get_pool_chunking_costs_cache(std::size_t pool_index) noexcept;

    // The costs of a parallel_executor on num_cores cores of the pool with
    // the given index: those cached in the pool's cache, else those that
    // compute gives, which are then cached. The executor's first core and
    // the active worker threads of the pool are part of the key only if
    // values for compositions are configured (the costs then depend on the
    // processing units). Costs whose key doesn't fit aren't cached.
    HPX_CXX_CORE_EXPORT template <typename F>
    chunking_costs get_pool_chunking_costs(std::size_t const pool_index,
        std::size_t const num_cores, bool const compositions,
        std::size_t const first, std::size_t const available, F&& compute)
    {
        // pools whose index differs by a multiple of the number of caches
        // share one, told apart by the pool_tag of the key
        std::optional<std::uint64_t> const key = pool_chunking_costs_key::make(
            pool_index / num_pool_chunking_costs_caches, compositions,
            compositions ? first : 0, compositions ? available : 0, num_cores);
        if (!key)
        {
            return compute_chunking_costs(HPX_FORWARD(F, compute));
        }
        return get_pool_chunking_costs_cache(pool_index)
            .get(*key, HPX_FORWARD(F, compute));
    }
    /// \endcond
}    // namespace hpx::execution::experimental::detail
