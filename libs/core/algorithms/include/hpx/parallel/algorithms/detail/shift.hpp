//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/move_runs.hpp>
#include <hpx/parallel/algorithms/detail/rotate.hpp>
#include <hpx/parallel/algorithms/for_each.hpp>
#include <hpx/parallel/util/detail/chunk_size.hpp>
#include <hpx/parallel/util/detail/transfer_task_size.hpp>
#include <hpx/parallel/util/foreach_partitioner.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <memory>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    // The number of cores the policy uses for moving count elements.
    HPX_CXX_CORE_EXPORT template <typename RandIter, typename ExPolicy>
    std::size_t cores_for_moves(ExPolicy const& policy, std::size_t count)
    {
        auto const move_element =
            hpx::threads::detail::with_task_size([](std::size_t) {},
                util::detail::element_access_size<1, RandIter, RandIter>());
        auto const duration =
            util::detail::get_iteration_duration(policy, move_element, count);
        std::size_t const elements =
            util::detail::get_iteration_elements<ExPolicy, RandIter>(
                move_element, duration);
        std::size_t const groups = (count + elements - 1) / elements;
        if (util::detail::runs_on_one_core(policy, duration, groups))
        {
            return 1;
        }
        return (std::max) (static_cast<std::size_t>(1),
            hpx::execution::experimental::processing_units_count(
                policy.parameters(), policy.executor(), duration, groups));
    }

    // Runs f, which returns nothing, on one core: through the executor, as the
    // partitioners run such loops. An executor that only runs bulk operations
    // is given one of a single element.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F>
    void run_on_one_core(ExPolicy const& policy, F&& f)
    {
        using executor_type = std::decay_t<decltype(policy.executor())>;
        if constexpr (hpx::traits::is_one_way_executor_v<executor_type> ||
            hpx::traits::is_two_way_executor_v<executor_type>)
        {
            execution::sync_execute(policy.executor(), HPX_FORWARD(F, f));
        }
        else
        {
            // (the bulk operations of an executor may not be const)
            executor_type exec = policy.executor();
            execution::bulk_sync_execute(
                exec, [&f](std::size_t) { f(); },
                hpx::util::counting_shape(std::size_t(1)));
        }
    }

    // Shifts the elements of a range of size elements by n to the front
    // (Left) or to the back. The elements i, i + n, i + 2n, ... (counted from
    // the end they are shifted to) move by one place each: they are one
    // iteration, independent of those for the other i below n.
    HPX_CXX_CORE_EXPORT template <bool Left, typename RandIter>
    struct shift_iteration
    {
        RandIter first;
        std::size_t size;
        std::size_t n;

        // moves count elements to the position to, counted from the end they
        // are shifted to
        void move(std::size_t const to, std::size_t const count) const
        {
            auto const at = [this](std::size_t const pos) {
                return first +
                    static_cast<std::iter_difference_t<RandIter>>(pos);
            };
            if constexpr (Left)
            {
                move_run(at(to + n), at(to + n + count), at(to));
            }
            else
            {
                std::size_t const end = size - to;
                move_run(at(end - count - n), at(end - n), at(end - count));
            }
        }

        void operator()(RandIter, std::size_t count, std::size_t begin) const
        {
            // blocks of elements that are next to each other
            constexpr std::size_t block_size = (std::max) (std::size_t(1),
                1024 / sizeof(std::iter_value_t<RandIter>));
            while (count != 0)
            {
                std::size_t const block = (std::min) (count, block_size);
                for (std::size_t to = begin; to + n < size; to += n)
                {
                    move(to, (std::min) (block, size - n - to));
                }
                begin += block;
                count -= block;
            }
        }
    };

    // Calls save for all chunks, each of which copies saved bytes and later
    // moves chunk bytes: on the calling thread if the chunks are short, as
    // starting another loop would take longer than what it saves.
    HPX_CXX_CORE_EXPORT template <typename ForEachChunk, typename F>
    void save_chunks(ForEachChunk const& for_each_chunk,
        std::size_t const chunks, std::size_t const saved,
        std::size_t const chunk, F const& save)
    {
        if (chunks * saved <= 32768 && chunk <= 65536)
        {
            hpx::util::counting_iterator<std::size_t> const begin(0);
            std::for_each(
                begin, begin + static_cast<std::ptrdiff_t>(chunks), save);
        }
        else
        {
            for_each_chunk(save);
        }
    }

    // Shifts by few elements: in chunks of more than n elements. Each
    // overwrites n elements that the one next to it reads, so all chunks
    // first save those they read.
    HPX_CXX_CORE_EXPORT template <bool Left, typename ExPolicy,
        typename RandIter>
    void parallel_shift_through_buffer(ExPolicy const& policy,
        RandIter const first, std::size_t const size, std::size_t const n,
        std::size_t const chunks)
    {
        using value_type = std::iter_value_t<RandIter>;

        auto const at = [first](std::size_t const pos) {
            return first + static_cast<std::iter_difference_t<RandIter>>(pos);
        };
        // the elements chunk i writes: from chunk_first(i) to
        // chunk_first(i + 1)
        auto const chunk_first = [=](std::size_t const i) {
            return (Left ? 0 : n) + (size - n) * i / chunks;
        };

        std::unique_ptr<value_type[]> const buffer(new value_type[n * chunks]);
        auto const saved = [n, p = buffer.get()](std::size_t const i) {
            return p + static_cast<std::ptrdiff_t>(i * n);
        };

        auto const for_each_chunk = [&](auto&& f) {
            using index_iterator = hpx::util::counting_iterator<std::size_t>;
            detail::for_each_n<index_iterator>().call(policy, index_iterator(0),
                chunks,
                hpx::threads::detail::with_task_size(
                    HPX_FORWARD(decltype(f), f),
                    hpx::threads::task_size::large),
                hpx::identity_v);
        };

        save_chunks(for_each_chunk, chunks, n * sizeof(value_type),
            (size - n) / chunks * sizeof(value_type), [=](std::size_t const i) {
                RandIter const from =
                    at(Left ? chunk_first(i + 1) : chunk_first(i) - n);
                std::copy(
                    from, from + static_cast<std::ptrdiff_t>(n), saved(i));
            });
        for_each_chunk([=](std::size_t const i) {
            std::size_t const begin = chunk_first(i);
            std::size_t const end = chunk_first(i + 1);
            auto const save_end = saved(i) + static_cast<std::ptrdiff_t>(n);
            if constexpr (Left)
            {
                std::copy(saved(i), save_end,
                    std::copy(at(begin + n), at(end), at(begin)));
            }
            else
            {
                std::copy_backward(saved(i), save_end,
                    std::copy_backward(at(begin), at(end - n), at(end)));
            }
        });
    }

    // Shifts the size elements from first on by n, 0 < n < size, in parallel if
    // that is worth it (returns false if not). For policies that run
    // synchronously.
    HPX_CXX_CORE_EXPORT template <bool Left, typename ExPolicy,
        typename RandIter>
    bool parallel_shift(ExPolicy const& policy, RandIter const first,
        std::size_t const size, std::size_t const n)
    {
        using value_type = std::iter_value_t<RandIter>;

        // the least number of iterations for a core
        constexpr std::size_t min_elements =
            (std::max) (std::size_t(1), 1024 / sizeof(value_type));
        // the elements in the buffer are at most this part of those moved
        constexpr std::size_t buffer_fraction = 8;

        std::size_t const moved = size - n;
        std::size_t const iterations = (std::min) (n, moved);
        std::size_t const cores = cores_for_moves<RandIter>(policy, moved);
        std::size_t const cores_parts =
            (std::min) (cores, iterations / min_elements);
        std::size_t const cores_buffer = rotates_through_buffer_v<value_type> ?
            (std::min) (cores, moved / (buffer_fraction * n)) :
            0;
        if ((std::max) (cores_parts, cores_buffer) <= 1)
        {
            return false;
        }

        if constexpr (rotates_through_buffer_v<value_type>)
        {
            if (cores_buffer > cores_parts)
            {
                parallel_shift_through_buffer<Left>(
                    policy, first, size, n, cores_buffer);
                return true;
            }
        }

        // all elements of an iteration, each read and written
        hpx::threads::task_size_and_time iteration_size{
            hpx::threads::task_size::unknown, hpx::chrono::picoseconds(0)};
        if constexpr (hpx::traits::detail::builtin_operand<value_type>)
        {
            std::size_t const footprint =
                (moved + iterations - 1) / iterations * sizeof(value_type);
            iteration_size =
                util::detail::memory_task_size(2 * footprint, footprint);
        }
        util::foreach_partitioner<ExPolicy>::call(policy, first, iterations,
            hpx::threads::detail::with_task_size(
                shift_iteration<Left, RandIter>{first, size, n},
                iteration_size),
            [](auto&& it) { return it; });
        return true;
    }
}    // namespace hpx::parallel::detail
