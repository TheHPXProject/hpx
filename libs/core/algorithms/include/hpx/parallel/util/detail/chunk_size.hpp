//  Copyright (c) 2007-2025 Hartmut Kaiser
//  Copyright (c) 2026 Sai Charan Arvapally
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/properties.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/parallel/util/detail/chunk_size_iterator.hpp>
#include <hpx/parallel/util/detail/elements_per_task_size.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::util::detail {

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    void update_policy_processing_units_count(
        ExPolicy& policy, std::size_t cores)
    {
        using exec_type = typename std::decay_t<ExPolicy>::executor_type;

        if constexpr (std::derived_from<exec_type,
                          hpx::execution::parallel_executor>)
        {
            exec_type exec = policy.executor();
            auto& base_exec =
                static_cast<hpx::execution::parallel_executor&>(exec);
            if (cores == 0)
            {
                auto* pool = base_exec.pool_ ?
                    base_exec.pool_ :
                    hpx::threads::detail::get_self_or_default_pool();
                cores = pool->get_active_os_thread_count();
            }
            base_exec.num_cores_ = cores;
            policy = hpx::execution::experimental::create_rebound_policy(
                policy, HPX_MOVE(exec));
        }
        else if constexpr (requires {
                               policy.query(hpx::execution::experimental::
                                                with_processing_units_count_t{},
                                   cores);
                           })
        {
            // For policies that support query(), check if the query returns
            // a policy with the same executor type. If not (e.g., for
            // resiliency executors), use the executor's query directly.
            using queried_policy_type = decltype(policy.query(
                hpx::execution::experimental::with_processing_units_count_t{},
                cores));
            using queried_exec_type =
                typename std::decay_t<queried_policy_type>::executor_type;

            if constexpr (std::is_same_v<queried_exec_type, exec_type>)
            {
                // Same executor type, direct assignment is safe
                policy = policy.query(hpx::execution::experimental::
                                          with_processing_units_count_t{},
                    cores);
            }
            else
            {
                // Different executor type (e.g., resiliency executor),
                // use the executor's query and rebind the policy
                auto updated_exec = hpx::experimental::prefer(
                    hpx::execution::experimental::with_processing_units_count,
                    policy.executor(), cores);
                policy = hpx::execution::experimental::create_rebound_policy(
                    policy, HPX_MOVE(updated_exec));
            }
        }
        else if constexpr (
            hpx::execution::experimental::has_query_v<exec_type const&,
                hpx::execution::experimental::with_processing_units_count_t,
                std::size_t>)
        {
            policy = hpx::execution::experimental::create_rebound_policy(policy,
                hpx::execution::experimental::with_processing_units_count(
                    policy.executor(), cores));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename F, typename Future, typename FwdIter>
    // requires traits::is_future<Future>
    void add_ready_future(
        std::vector<Future>& workitems, F&& f, FwdIter first, std::size_t count)
    {
        // the future's value type may differ from the result type of f (see
        // partitioner_result_t)
        using result_type = hpx::traits::future_traits_t<Future>;
        workitems.push_back(hpx::make_ready_future(
            static_cast<result_type>(HPX_FORWARD(F, f)(first, count))));
    }

    HPX_CXX_CORE_EXPORT template <typename F, typename FwdIter>
    void add_ready_future(std::vector<hpx::future<void>>& workitems, F&& f,
        FwdIter first, std::size_t count)
    {
        HPX_FORWARD(F, f)(first, count);
        workitems.push_back(hpx::make_ready_future());
    }

    HPX_CXX_CORE_EXPORT template <typename F, typename FwdIter>
    void add_ready_future(std::vector<hpx::shared_future<void>>& workitems,
        F&& f, FwdIter first, std::size_t count)
    {
        HPX_FORWARD(F, f)(first, count);
        workitems.push_back(hpx::make_ready_future());
    }

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT constexpr void adjust_chunk_size_and_max_chunks(
        std::size_t const cores, std::size_t const count,
        std::size_t& max_chunks, std::size_t& chunk_size,
        bool const has_variable_chunk_size = false) noexcept
    {
        if (max_chunks == 0)
        {
            if (chunk_size == 0)
            {
                std::size_t const cores_times_4 = 4 * cores;    // -V112

                // try to calculate chunk-size and maximum number of chunks
                chunk_size = (count + cores_times_4 - 1) / cores_times_4;

                max_chunks = (count + chunk_size - 1) / chunk_size;

                // we should not consider more chunks than we have elements
                max_chunks = (std::min) (max_chunks, count);    // -V112

                // we should not make chunks smaller than what's determined by
                // the max chunk size
                chunk_size = (std::max) (chunk_size,
                    (count + max_chunks - 1) / max_chunks);
            }
            else
            {
                // max_chunks == 0 && chunk_size != 0
                max_chunks = (count + chunk_size - 1) / chunk_size;
            }
            return;
        }

        if (has_variable_chunk_size)
        {
            HPX_ASSERT(chunk_size != 0);
            return;
        }

        if (chunk_size == 0)
        {
            // max_chunks != 0
            chunk_size = (count + max_chunks - 1) / max_chunks;

            max_chunks = (count + chunk_size - 1) / chunk_size;
        }
        else
        {
            // max_chunks != 0 && chunk_size != 0

            // in this case we make sure that there are no more chunks than
            // max_chunks
            std::size_t const calculated_max_chunks =
                (count + chunk_size - 1) / chunk_size;

            if (calculated_max_chunks > max_chunks)
            {
                chunk_size = (count + max_chunks - 1) / max_chunks;
            }
            else if (calculated_max_chunks < max_chunks)
            {
                max_chunks = calculated_max_chunks;
            }
        }
    }

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename IterOrR>
    constexpr auto next_or_subrange(IterOrR const& target, std::size_t first,
        [[maybe_unused]] std::size_t size)
    {
        if constexpr (hpx::traits::is_iterator_v<IterOrR> ||
            std::is_integral_v<IterOrR>)
        {
            return parallel::detail::next(target, first);
        }
        else
        {
            return hpx::util::subrange(target, first, size);
        }
    }

    // The run time of one iteration of f for parameters that take it from the
    // task size of the loop body (extract_uses_task_size_v), without running
    // f; null_duration for all others.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F>
    hpx::chrono::steady_duration get_iteration_duration(
        ExPolicy& policy, F const& f, std::size_t const count)
    {
        using parameters_type =
            hpx::execution::experimental::extract_executor_parameters_t<
                std::decay_t<ExPolicy>>;
        if constexpr (hpx::execution::experimental::extract_uses_task_size_v<
                          parameters_type>)
        {
            // the parameters object doesn't invoke the test function
            constexpr auto no_test = [](std::size_t) -> std::size_t {
                return 0;
            };
            return hpx::execution::experimental::measure_iteration(
                policy.parameters(), policy.executor(),
                hpx::threads::detail::with_task_size_of(no_test, f), count);
        }
        else
        {
            return hpx::chrono::null_duration;
        }
    }

    // The number of elements the loop body f handles in the time its task
    // size stands for (see elements_per_task_size), if the run time of an
    // iteration was taken from that size (see get_iteration_duration), one
    // otherwise. The parameters object is then given the number of groups of
    // that many elements instead of the number of iterations, as the run time
    // of an iteration can't be less than that of the smallest task size, and
    // the chunk size it returns is a number of groups.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename IterOrR,
        typename F>
    std::size_t get_iteration_elements(F const& f,
        hpx::chrono::steady_duration const& iteration_duration) noexcept
    {
        if (!iteration_duration)
        {
            return 1;
        }
        return elements_per_task_size<ExPolicy, IterOrR>(f);
    }

    HPX_CXX_CORE_EXPORT template <typename Stride>
    [[nodiscard]] constexpr std::size_t strided_iteration_count(
        std::size_t const distance, Stride const stride) noexcept
    {
        HPX_ASSERT(stride > 0);
        auto const step = static_cast<std::size_t>(stride);
        if (step == 1)
        {
            return distance;
        }
        return distance / step + (distance % step != 0 ? 1 : 0);
    }

    HPX_CXX_CORE_EXPORT template <typename Stride>
    [[nodiscard]] constexpr std::size_t strided_chunk_distance(
        std::size_t const chunk_calls, std::size_t const remaining_distance,
        Stride const stride) noexcept
    {
        HPX_ASSERT(stride > 0);
        if (chunk_calls == 0 || remaining_distance == 0)
        {
            return 0;
        }
        auto const step = static_cast<std::size_t>(stride);
        if (step == 1)
        {
            return (std::min) (chunk_calls, remaining_distance);
        }
        return chunk_calls > remaining_distance / step ? remaining_distance :
                                                         chunk_calls * step;
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Stride>
    std::size_t compute_strided_chunk_parameters(ExPolicy& policy,
        hpx::chrono::steady_duration const& iteration_duration,
        std::size_t const elements, std::size_t const count,
        Stride const stride, std::size_t& cores, std::size_t& max_chunks)
    {
        std::size_t const num_calls = strided_iteration_count(count, stride);
        std::size_t const groups = strided_iteration_count(num_calls, elements);

        cores = hpx::execution::experimental::processing_units_count(
            policy.parameters(), policy.executor(), iteration_duration, groups);

        max_chunks = hpx::execution::experimental::maximal_number_of_chunks(
            policy.parameters(), policy.executor(), cores, groups);

        std::size_t chunk_size =
            hpx::execution::experimental::get_chunk_size(policy.parameters(),
                policy.executor(), iteration_duration, cores, groups);

        // make sure, chunk size and max_chunks are consistent
        adjust_chunk_size_and_max_chunks(cores, groups, max_chunks, chunk_size);
        chunk_size = strided_chunk_distance(chunk_size, num_calls, elements);
        return strided_chunk_distance(chunk_size, count, stride);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Stride>
    std::size_t init_variable_chunk_parameters(ExPolicy& policy,
        std::size_t const count, Stride const stride, std::size_t& cores)
    {
        std::size_t const num_calls = strided_iteration_count(count, stride);

        cores = hpx::execution::experimental::processing_units_count(
            policy.parameters(), policy.executor(), hpx::chrono::null_duration,
            num_calls);

        std::size_t max_chunks =
            hpx::execution::experimental::maximal_number_of_chunks(
                policy.parameters(), policy.executor(), cores, num_calls);

        // we should not consider more chunks than we have elements
        if (max_chunks != 0)
        {
            max_chunks = (std::min) (max_chunks, num_calls);
        }
        return max_chunks;
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Stride>
    std::size_t next_variable_strided_chunk(ExPolicy& policy,
        std::size_t const cores, std::size_t& max_chunks,
        std::size_t const count, Stride const stride)
    {
        std::size_t const remaining_calls =
            strided_iteration_count(count, stride);
        std::size_t chunk_size = hpx::execution::experimental::get_chunk_size(
            policy.parameters(), policy.executor(), hpx::chrono::null_duration,
            cores, remaining_calls);

        // make sure, chunk size and max_chunks are consistent
        adjust_chunk_size_and_max_chunks(
            cores, remaining_calls, max_chunks, chunk_size, true);

        return strided_chunk_distance(chunk_size, count, stride);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F,
        typename IterOrR, typename Stride = std::size_t>
    hpx::util::iterator_range<chunk_size_iterator<IterOrR>>
    get_bulk_iteration_shape(ExPolicy& policy, F const& f, IterOrR& it_or_r,
        std::size_t& count, std::size_t& cores, Stride s = Stride(1))
    {
        if (count == 0)
        {
            cores = 1;
            auto it = chunk_size_iterator(it_or_r, 1);
            return hpx::util::iterator_range(it, it);
        }

        Stride stride = s;
        std::size_t const num_calls = strided_iteration_count(count, stride);
        auto const iteration_duration =
            get_iteration_duration(policy, f, num_calls);
        std::size_t const elements = static_cast<std::size_t>(stride) == 1 ?
            get_iteration_elements<ExPolicy, IterOrR>(f, iteration_duration) :
            std::size_t(1);

        std::size_t max_chunks = 0;
        std::size_t const chunk_size = compute_strided_chunk_parameters(policy,
            iteration_duration, elements, count, stride, cores, max_chunks);

        auto last = next_or_subrange(it_or_r, count, 0);

        // Report the calculated parameters to the corresponding parameters
        // object.
        hpx::execution::experimental::collect_execution_parameters(
            policy.parameters(), policy.executor(), count, cores, max_chunks,
            chunk_size);

        // update executor with new values
        update_policy_processing_units_count(policy, cores);

        auto shape_begin = chunk_size_iterator(it_or_r, chunk_size, count);
        auto shape_end = chunk_size_iterator(last, chunk_size, count, count);

        return hpx::util::iterator_range(shape_begin, shape_end);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Future,
        typename F1, typename IterOrR, typename Stride = std::size_t>
    hpx::util::iterator_range<chunk_size_iterator<IterOrR>>
    get_bulk_iteration_shape(ExPolicy& policy, std::vector<Future>& workitems,
        F1&& f1, IterOrR& it_or_r, std::size_t& count, std::size_t& cores,
        Stride s = Stride(1))
    {
        if (count == 0)
        {
            cores = 1;
            auto it = chunk_size_iterator(it_or_r, 1);
            return hpx::util::iterator_range(it, it);
        }

        Stride stride = s;

        auto test_function = [&](std::size_t test_chunk_size) -> std::size_t {
            if (test_chunk_size == 0)
                return 0;

            std::size_t const test_distance =
                strided_chunk_distance(test_chunk_size, count, stride);
            if (test_distance == 0)
                return 0;

            add_ready_future(workitems, f1, it_or_r, test_distance);

            count -= test_distance;
            it_or_r = next_or_subrange(it_or_r, test_distance, count);

            return strided_iteration_count(test_distance, stride);
        };

        std::size_t const initial_calls =
            strided_iteration_count(count, stride);

        // note: running the test function will modify 'count'
        auto iteration_duration =
            hpx::execution::experimental::measure_iteration(policy.parameters(),
                policy.executor(),
                hpx::threads::detail::with_task_size_of(test_function, f1),
                initial_calls);

        if (count == 0)
        {
            cores = 1;
            auto it = chunk_size_iterator(it_or_r, 1);
            return hpx::util::iterator_range(it, it);
        }

        std::size_t max_chunks = 0;
        std::size_t const chunk_size = compute_strided_chunk_parameters(policy,
            iteration_duration, std::size_t(1), count, stride, cores,
            max_chunks);

        auto last = next_or_subrange(it_or_r, count, 0);

        // Report the calculated parameters to the corresponding parameters
        // object.
        hpx::execution::experimental::collect_execution_parameters(
            policy.parameters(), policy.executor(), count, cores, max_chunks,
            chunk_size);

        // update executor with new values
        update_policy_processing_units_count(policy, cores);

        auto shape_begin = chunk_size_iterator(it_or_r, chunk_size, count);
        auto shape_end = chunk_size_iterator(last, chunk_size, count, count);

        return hpx::util::iterator_range(shape_begin, shape_end);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename IterOrR,
        typename Stride = std::size_t>
    std::vector<hpx::tuple<IterOrR, std::size_t>>
    get_bulk_iteration_shape_variable(ExPolicy& policy, IterOrR& it_or_r,
        std::size_t& count, std::size_t& cores, Stride s = Stride(1))
    {
        using tuple_type = hpx::tuple<IterOrR, std::size_t>;
        std::vector<tuple_type> shape;

        if (count == 0)
        {
            cores = 1;
            return shape;
        }

        Stride stride = s;
        std::size_t max_chunks =
            init_variable_chunk_parameters(policy, count, stride, cores);

        while (count != 0)
        {
            std::size_t const chunk = next_variable_strided_chunk(
                policy, cores, max_chunks, count, stride);

            shape.emplace_back(it_or_r, chunk);

            count -= chunk;
            it_or_r = next_or_subrange(it_or_r, chunk, count);
        }

        // Report the calculated parameters to the corresponding parameters
        // object.
        hpx::execution::experimental::collect_execution_parameters(
            policy.parameters(), policy.executor(), count, cores, max_chunks,
            static_cast<std::size_t>(-1));

        // update executor with new values
        update_policy_processing_units_count(policy, cores);

        return shape;
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Future,
        typename F1, typename FwdIter, typename Stride = std::size_t>
    decltype(auto) get_bulk_iteration_shape(std::false_type, ExPolicy& policy,
        std::vector<Future>& workitems, F1&& f1, FwdIter& begin,
        std::size_t& count, std::size_t& cores, Stride s = Stride(1))
    {
        return get_bulk_iteration_shape(
            policy, workitems, HPX_FORWARD(F1, f1), begin, count, cores, s);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Future,
        typename F1, typename FwdIter, typename Stride = std::size_t>
    decltype(auto) get_bulk_iteration_shape(std::true_type, ExPolicy& policy,
        std::vector<Future>& /* workitems */, F1&& /* f1 */, FwdIter& begin,
        std::size_t& count, std::size_t& cores, Stride s = Stride(1))
    {
        // variable chunk sizes don't run a testing function, so no work items
        // are created here
        return get_bulk_iteration_shape_variable(
            policy, begin, count, cores, s);
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Future, typename F, typename FwdIter>
    void add_ready_future_idx(std::vector<Future>& workitems, F&& f,
        FwdIter first, std::size_t base_idx, std::size_t count)
    {
        // the future's value type may differ from the result type of f (see
        // partitioner_result_t)
        using result_type = hpx::traits::future_traits_t<Future>;
        workitems.push_back(hpx::make_ready_future(static_cast<result_type>(
            HPX_FORWARD(F, f)(first, count, base_idx))));
    }

    HPX_CXX_CORE_EXPORT template <typename F, typename FwdIter>
    void add_ready_future_idx(std::vector<hpx::future<void>>& workitems, F&& f,
        FwdIter first, std::size_t base_idx, std::size_t count)
    {
        HPX_FORWARD(F, f)(first, count, base_idx);
        workitems.push_back(hpx::make_ready_future());
    }

    HPX_CXX_CORE_EXPORT template <typename F, typename FwdIter>
    void add_ready_future_idx(std::vector<hpx::shared_future<void>>& workitems,
        F&& f, FwdIter first, std::size_t base_idx, std::size_t count)
    {
        HPX_FORWARD(F, f)(first, count, base_idx);
        workitems.push_back(hpx::make_ready_future());
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F,
        typename FwdIter, typename Stride = std::size_t>
    hpx::util::iterator_range<
        parallel::util::detail::chunk_size_idx_iterator<FwdIter>>
    get_bulk_iteration_shape_idx(ExPolicy& policy, F const& f, FwdIter begin,
        std::size_t count, std::size_t& cores, Stride s = Stride(1))
    {
        using iterator =
            parallel::util::detail::chunk_size_idx_iterator<FwdIter>;

        if (count == 0)
        {
            cores = 1;
            auto it = iterator(begin, 1);
            return hpx::util::iterator_range(it, it);
        }

        Stride stride = s;
        std::size_t const num_calls = strided_iteration_count(count, stride);
        auto const iteration_duration =
            get_iteration_duration(policy, f, num_calls);
        std::size_t const elements = static_cast<std::size_t>(stride) == 1 ?
            get_iteration_elements<ExPolicy, FwdIter>(f, iteration_duration) :
            std::size_t(1);

        std::size_t max_chunks = 0;
        std::size_t const chunk_size = compute_strided_chunk_parameters(policy,
            iteration_duration, elements, count, stride, cores, max_chunks);

        FwdIter last = parallel::detail::next(begin, count);

        // Report the calculated parameters to the corresponding parameters
        // object.
        hpx::execution::experimental::collect_execution_parameters(
            policy.parameters(), policy.executor(), count, cores, max_chunks,
            chunk_size);

        // update executor with new values
        update_policy_processing_units_count(policy, cores);

        iterator shape_begin(begin, chunk_size, count, 0, 0);
        iterator shape_end(last, chunk_size, count, count, 0);

        return hpx::util::iterator_range(shape_begin, shape_end);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Future,
        typename F1, typename FwdIter, typename Stride = std::size_t>
    hpx::util::iterator_range<
        parallel::util::detail::chunk_size_idx_iterator<FwdIter>>
    get_bulk_iteration_shape_idx(ExPolicy& policy,
        std::vector<Future>& workitems, F1&& f1, FwdIter begin,
        std::size_t count, std::size_t& cores, Stride s = Stride(1))
    {
        using iterator =
            parallel::util::detail::chunk_size_idx_iterator<FwdIter>;

        if (count == 0)
        {
            cores = 1;
            auto it = iterator(begin, 1);
            return hpx::util::iterator_range(it, it);
        }

        Stride stride = s;

        std::size_t base_idx = 0;
        auto test_function = [&](std::size_t test_chunk_size) -> std::size_t {
            if (test_chunk_size == 0)
                return 0;

            std::size_t const test_distance =
                strided_chunk_distance(test_chunk_size, count, stride);
            if (test_distance == 0)
                return 0;

            add_ready_future_idx(
                workitems, f1, begin, base_idx, test_distance);

            begin = parallel::detail::next(begin, count, test_distance);

            base_idx += test_distance;
            count -= test_distance;

            return strided_iteration_count(test_distance, stride);
        };

        std::size_t const initial_calls =
            strided_iteration_count(count, stride);

        // note: running the test function will modify 'count'
        auto iteration_duration =
            hpx::execution::experimental::measure_iteration(policy.parameters(),
                policy.executor(),
                hpx::threads::detail::with_task_size_of(test_function, f1),
                initial_calls);

        if (count == 0)
        {
            cores = 1;
            auto it = iterator(begin, 1);
            return hpx::util::iterator_range(it, it);
        }

        std::size_t max_chunks = 0;
        std::size_t const chunk_size = compute_strided_chunk_parameters(policy,
            iteration_duration, std::size_t(1), count, stride, cores,
            max_chunks);

        FwdIter last = parallel::detail::next(begin, count);

        // Report the calculated parameters to the corresponding parameters
        // object.
        hpx::execution::experimental::collect_execution_parameters(
            policy.parameters(), policy.executor(), count, cores, max_chunks,
            chunk_size);

        // update executor with new values
        update_policy_processing_units_count(policy, cores);

        iterator shape_begin(begin, chunk_size, count, 0, base_idx);
        iterator shape_end(last, chunk_size, count, count, base_idx);

        return hpx::util::iterator_range(shape_begin, shape_end);
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Stride = std::size_t>
    std::vector<hpx::tuple<FwdIter, std::size_t, std::size_t>>
    get_bulk_iteration_shape_idx_variable(ExPolicy& policy, FwdIter first,
        std::size_t count, std::size_t& cores, Stride s = Stride(1))
    {
        using tuple_type = hpx::tuple<FwdIter, std::size_t, std::size_t>;
        std::vector<tuple_type> shape;

        if (count == 0)
        {
            cores = 1;
            return shape;
        }

        Stride stride = s;
        std::size_t max_chunks =
            init_variable_chunk_parameters(policy, count, stride, cores);

        std::size_t base_idx = 0;
        while (count != 0)
        {
            std::size_t const chunk = next_variable_strided_chunk(
                policy, cores, max_chunks, count, stride);

            shape.emplace_back(first, chunk, base_idx);

            first = parallel::detail::next(first, count, chunk);

            count -= chunk;
            base_idx += chunk;
        }

        // Report the calculated parameters to the corresponding parameters
        // object.
        hpx::execution::experimental::collect_execution_parameters(
            policy.parameters(), policy.executor(), count, cores, max_chunks,
            static_cast<std::size_t>(-1));

        // update executor with new values
        update_policy_processing_units_count(policy, cores);

        return shape;
    }
}    // namespace hpx::parallel::util::detail
