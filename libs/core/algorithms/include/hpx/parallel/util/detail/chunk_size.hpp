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

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <bit>
#include <chrono>
#include <concepts>
#include <optional>
#include <ratio>
#include <type_traits>
#include <utility>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::util::detail {

    // An executor whose with_processing_units_count returns an executor of
    // its own type, which can then be assigned to it
    template <typename Executor>
    concept keeps_type_with_processing_units_count =
        std::assignable_from<Executor&, Executor&&> &&
        requires(Executor exec, std::size_t cores) {
            {
                hpx::execution::experimental::with_processing_units_count(
                    HPX_MOVE(exec), cores)
            } -> std::same_as<Executor>;
        };

    // The executor using the given number of cores: exec itself if it can't be
    // told how many to use.
    HPX_CXX_CORE_EXPORT template <typename Executor>
    [[nodiscard]] auto executor_with_processing_units_count(
        Executor exec, std::size_t const cores)
    {
        HPX_ASSERT(cores != 0);

        if constexpr (std::derived_from<Executor,
                          hpx::execution::parallel_executor>)
        {
            // (its with_processing_units_count may return an executor of the
            // type of its base)
            static_cast<hpx::execution::parallel_executor&>(exec).num_cores_ =
                cores;
            return exec;
        }
        else
        {
            return hpx::experimental::prefer(
                hpx::execution::experimental::with_processing_units_count,
                HPX_MOVE(exec), cores);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    void update_policy_processing_units_count(
        ExPolicy& policy, std::size_t cores)
    {
        using exec_type = typename std::decay_t<ExPolicy>::executor_type;

        if constexpr (std::derived_from<exec_type,
                          hpx::execution::parallel_executor>)
        {
            // the executor of the policy is changed in place: a policy
            // rebound to an executor of its own type is the same policy with
            // that executor
            auto& base_exec = static_cast<hpx::execution::parallel_executor&>(
                policy.executor());
            if (cores == 0)
            {
                auto* pool = base_exec.pool_ ?
                    base_exec.pool_ :
                    hpx::threads::detail::get_self_or_default_pool();
                cores = pool->get_active_os_thread_count();
            }
            base_exec.num_cores_ = cores;
        }
        else if constexpr (keeps_type_with_processing_units_count<exec_type>)
        {
            // the same for an executor that keeps its type, moved from the
            // policy to keep from copying it (and the state it may share)
            policy.executor() =
                hpx::execution::experimental::with_processing_units_count(
                    HPX_MOVE(policy.executor()), cores);
        }
        else if constexpr (
            hpx::execution::experimental::has_query_v<exec_type const&,
                hpx::execution::experimental::with_processing_units_count_t,
                std::size_t>)
        {
            // any other executor that answers the query: the policy is
            // rebound to the executor it returns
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
    // f. When a measuring chunk cannot run, EstimateIfNoTest uses the same
    // task size estimate; otherwise the result is null_duration.
    HPX_CXX_CORE_EXPORT template <bool EstimateIfNoTest = false,
        typename ExPolicy, typename F>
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
        else if constexpr (EstimateIfNoTest)
        {
            // A reshaped chunk can't be run without the reshape. Use the
            // loop body's task size to estimate an iteration instead.
            constexpr auto no_test = [](std::size_t) -> std::size_t {
                return 0;
            };
            auto const duration =
                hpx::execution::experimental::task_size_chunk_size{}
                    .measure_iteration(policy.executor(),
                        hpx::threads::detail::with_task_size_of(no_test, f),
                        count);

            // The measuring parameters divide a nanosecond target by this
            // duration in nanoseconds, so retain a positive divisor.
            if (duration && duration.value() < std::chrono::nanoseconds(1))
            {
                return std::chrono::nanoseconds(1);
            }
            return duration;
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

    // Whether a loop of the policy, with chunk results of type Result, may
    // run on one core through the executor's sync_execute on the policy it is
    // given, as the partitions do for a loop that gets one core and one chunk.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Result>
    inline constexpr bool may_run_on_one_core_v =
        !hpx::is_async_execution_policy_v<ExPolicy> &&
        !hpx::execution_policy_has_scheduler_executor_v<ExPolicy> &&
        std::is_void_v<Result> &&
        hpx::traits::is_one_way_executor_v<
            decltype(std::declval<ExPolicy const&>().executor())> &&
        !hpx::execution::experimental::extract_has_variable_chunk_size_v<
            hpx::execution::experimental::extract_executor_parameters_t<
                ExPolicy>> &&
        !hpx::execution::experimental::extract_invokes_testing_function_v<
            hpx::execution::experimental::extract_executor_parameters_t<
                ExPolicy>>;

    // Whether the parameters of the policy run a loop of count iterations of
    // the given run time on one core, as one chunk, told without determining
    // its cores and chunks (see hpx::execution::experimental::
    // runs_on_one_core); false if that can't be told.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    bool runs_on_one_core(ExPolicy const& policy,
        hpx::chrono::steady_duration const& iteration_duration,
        std::size_t const count) noexcept
    {
        return hpx::execution::experimental::runs_on_one_core(
            policy.parameters(), policy.executor(), iteration_duration, count);
    }

    // The run time of an iteration that the cores of the loop are chosen by.
    // It is the one get_iteration_duration returned, except for a loop body
    // whose cores cost more than those of other loops (see
    // task_size_and_time::core_cost): the parameters compare the loop's time
    // on one core with the executor's cost of a core, so that time is scaled
    // down by as much as the loop's cost of a core is above the executor's.
    // The chunk size still follows from the unscaled time. Nothing is scaled
    // on an executor without a cost of a core.
    //
    // A loop of count iterations that runs on one core with the unscaled time
    // would do so with the shorter one as well. Its time isn't scaled, so
    // that the executor isn't asked for its costs: that takes about 0.1 to
    // 0.2 us, which shows in the run time of a small loop, while
    // runs_on_one_core can mostly tell without asking.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F>
    hpx::chrono::steady_duration get_iteration_duration_for_cores(
        [[maybe_unused]] ExPolicy const& policy, [[maybe_unused]] F const& f,
        hpx::chrono::steady_duration const& iteration_duration,
        [[maybe_unused]] std::size_t const count)
    {
        using parameters_type =
            hpx::execution::experimental::extract_executor_parameters_t<
                std::decay_t<ExPolicy>>;
        if constexpr (hpx::execution::experimental::extract_uses_task_size_v<
                          parameters_type>)
        {
            auto const loop_cost =
                hpx::traits::get_task_timing<F>::call(f).core_cost;
            if (loop_cost.count() > 0 && iteration_duration &&
                !runs_on_one_core(policy, iteration_duration, count))
            {
                auto const core_cost =
                    hpx::execution::experimental::get_chunking_costs(
                        policy.executor())
                        .core_cost;
                if (core_cost.count() > 0)
                {
                    // the executor's share of what a core costs this loop
                    using nanoseconds =
                        std::chrono::duration<double, std::nano>;
                    double const share =
                        core_cost / nanoseconds(core_cost + loop_cost);

                    // (no time at all would stand for an unknown one)
                    using hpx::chrono::picoseconds;
                    return (std::max) (picoseconds(1),
                        std::chrono::round<picoseconds>(
                            share * iteration_duration.as_picoseconds()));
                }
            }
        }
        return iteration_duration;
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

        auto const iteration_duration =
            get_iteration_duration(policy, f, count);
        std::size_t const elements =
            get_iteration_elements<ExPolicy, IterOrR>(f, iteration_duration);
        std::size_t const groups = (count + elements - 1) / elements;

        auto const duration_for_cores = get_iteration_duration_for_cores(
            policy, f, iteration_duration, groups);

        // one chunk on one core, what the parameters would choose
        std::size_t max_chunks = 1;
        std::size_t chunk_size = groups;
        if (runs_on_one_core(policy, duration_for_cores, groups))
        {
            cores = 1;
        }
        else
        {
            cores = hpx::execution::experimental::processing_units_count(
                policy.parameters(), policy.executor(), duration_for_cores,
                groups);

            max_chunks = hpx::execution::experimental::maximal_number_of_chunks(
                policy.parameters(), policy.executor(), cores, groups);

            chunk_size = hpx::execution::experimental::get_chunk_size(
                policy.parameters(), policy.executor(), iteration_duration,
                cores, groups);

            // make sure, chunk size and max_chunks are consistent
            adjust_chunk_size_and_max_chunks(
                cores, groups, max_chunks, chunk_size);
        }
        chunk_size = (std::min) (chunk_size * elements, count);

        auto last = next_or_subrange(it_or_r, count, 0);
        Stride stride = s;

        if (stride != 1)
        {
            chunk_size = (std::max) (static_cast<std::size_t>(stride),
                (chunk_size + stride - 1) / stride * stride);
        }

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

            if (stride != 1)
            {
                // rounding up
                test_chunk_size = (std::max) (static_cast<std::size_t>(stride),
                    (test_chunk_size + stride - 1) / stride * stride);
            }

            // the test chunk must not run past the end of the sequence
            test_chunk_size = (std::min) (count, test_chunk_size);

            add_ready_future(workitems, f1, it_or_r, test_chunk_size);

            count -= test_chunk_size;
            it_or_r = next_or_subrange(it_or_r, test_chunk_size, count);

            return test_chunk_size;
        };

        // note: running the test function will modify 'count'
        auto iteration_duration =
            hpx::execution::experimental::measure_iteration(policy.parameters(),
                policy.executor(),
                hpx::threads::detail::with_task_size_of(test_function, f1),
                count);

        // the test chunk may have covered all elements
        if (count == 0)
        {
            cores = 1;
            auto it = chunk_size_iterator(it_or_r, 1);
            return hpx::util::iterator_range(it, it);
        }

        cores = hpx::execution::experimental::processing_units_count(
            policy.parameters(), policy.executor(), iteration_duration, count);

        std::size_t max_chunks =
            hpx::execution::experimental::maximal_number_of_chunks(
                policy.parameters(), policy.executor(), cores, count);

        std::size_t chunk_size =
            hpx::execution::experimental::get_chunk_size(policy.parameters(),
                policy.executor(), iteration_duration, cores, count);

        // make sure, chunk size and max_chunks are consistent
        adjust_chunk_size_and_max_chunks(cores, count, max_chunks, chunk_size);

        auto last = next_or_subrange(it_or_r, count, 0);

        if (stride != 1)
        {
            chunk_size = (std::max) (static_cast<std::size_t>(stride),
                (chunk_size + stride - 1) / stride * stride);
        }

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

        cores = hpx::execution::experimental::processing_units_count(
            policy.parameters(), policy.executor(), hpx::chrono::null_duration,
            count);

        std::size_t max_chunks =
            hpx::execution::experimental::maximal_number_of_chunks(
                policy.parameters(), policy.executor(), cores, count);

        Stride stride = s;

        // we should not consider more chunks than we have elements
        if (max_chunks != 0)
        {
            max_chunks = (std::min) (max_chunks, count);
        }

        while (count != 0)
        {
            std::size_t chunk_size =
                hpx::execution::experimental::get_chunk_size(
                    policy.parameters(), policy.executor(),
                    hpx::chrono::null_duration, cores, count);

            // make sure, chunk size and max_chunks are consistent
            adjust_chunk_size_and_max_chunks(
                cores, count, max_chunks, chunk_size, true);

            if (stride != 1)
            {
                chunk_size = (std::max) (static_cast<std::size_t>(stride),
                    (chunk_size + stride - 1) / stride * stride);
            }

            // in last chunk, consider only remaining number of elements
            std::size_t chunk = (std::min) (chunk_size, count);

            shape.emplace_back(it_or_r, chunk);

            chunk = (std::min) (count, chunk);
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

    HPX_CXX_CORE_EXPORT template <bool EstimateIfNoTest = false,
        typename ExPolicy, typename F, typename FwdIter,
        typename Stride = std::size_t>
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

        auto const iteration_duration =
            get_iteration_duration<EstimateIfNoTest>(policy, f, count);
        std::size_t const elements =
            get_iteration_elements<ExPolicy, FwdIter>(f, iteration_duration);
        std::size_t const groups = (count + elements - 1) / elements;

        auto const duration_for_cores = get_iteration_duration_for_cores(
            policy, f, iteration_duration, groups);

        // one chunk on one core, what the parameters would choose
        std::size_t max_chunks = 1;
        std::size_t chunk_size = groups;
        if (runs_on_one_core(policy, duration_for_cores, groups))
        {
            cores = 1;
        }
        else
        {
            cores = hpx::execution::experimental::processing_units_count(
                policy.parameters(), policy.executor(), duration_for_cores,
                groups);

            max_chunks = hpx::execution::experimental::maximal_number_of_chunks(
                policy.parameters(), policy.executor(), cores, groups);

            chunk_size = hpx::execution::experimental::get_chunk_size(
                policy.parameters(), policy.executor(), iteration_duration,
                cores, groups);

            if constexpr (EstimateIfNoTest)
            {
                if (iteration_duration)
                {
                    // A one-group estimate is too small to amortize merge's
                    // diagonal searches. Use one chunk per core instead.
                    if (chunk_size == 1)
                    {
                        chunk_size = (groups + cores - 1) / cores;
                    }

                    // A merge chunk locates both bounds with two binary
                    // searches. Give its merge work at least four times the
                    // searches' worst-case comparison count.
                    auto const min_chunk_size = (std::min) (groups,
                        std::size_t(16) * std::bit_width(groups));
                    chunk_size = (std::max) (chunk_size, min_chunk_size);
                }
            }

            // make sure, chunk size and max_chunks are consistent
            adjust_chunk_size_and_max_chunks(
                cores, groups, max_chunks, chunk_size);
        }
        chunk_size = (std::min) (chunk_size * elements, count);

        FwdIter last = parallel::detail::next(begin, count);
        Stride stride = s;

        if (stride != 1)
        {
            chunk_size = (std::max) (static_cast<std::size_t>(stride),
                (chunk_size + stride - 1) / stride * stride);
        }

        // Report the calculated parameters to the corresponding parameters
        // object.
        hpx::execution::experimental::collect_execution_parameters(
            policy.parameters(), policy.executor(), count, cores, max_chunks,
            chunk_size);

        // update executor with new values
        update_policy_processing_units_count(policy, cores);

        using iterator =
            parallel::util::detail::chunk_size_idx_iterator<FwdIter>;

        iterator shape_begin(begin, chunk_size, count, 0, 0);
        iterator shape_end(last, chunk_size, count, count, 0);

        return hpx::util::iterator_range(shape_begin, shape_end);
    }

    // Whether the parameters of the policy run a loop of count iterations of
    // f on one core, as one chunk of chunk_size iterations (see
    // runs_on_one_core); if so, that is reported to the parameters object,
    // as the shape functions do to that of their copy of the policy (the
    // policy may be const here). Such a loop runs through sync_execute,
    // which doesn't use the executor's number of cores, so its policy
    // needn't be copied to rebind its executor to the core, as the shape
    // functions do.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename IterOrR,
        typename F>
    bool is_one_core_loop(ExPolicy& policy, F const& f, std::size_t const count,
        std::size_t const chunk_size)
    {
        if (count == 0)
        {
            return false;
        }

        auto const iteration_duration =
            get_iteration_duration(policy, f, count);
        std::size_t const elements =
            get_iteration_elements<ExPolicy, IterOrR>(f, iteration_duration);
        std::size_t const groups = (count + elements - 1) / elements;
        if (!runs_on_one_core(policy,
                get_iteration_duration_for_cores(
                    policy, f, iteration_duration, groups),
                groups))
        {
            return false;
        }

        auto params = policy.parameters();
        hpx::execution::experimental::collect_execution_parameters(
            params, policy.executor(), count, 1, 1, chunk_size);
        return true;
    }

    // The shape get_bulk_iteration_shape gives a loop that is_one_core_loop
    // runs on one core, if it does, else none.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F,
        typename IterOrR>
    std::optional<hpx::util::iterator_range<chunk_size_iterator<IterOrR>>>
    get_one_core_shape(ExPolicy& policy, F const& f, IterOrR const& it_or_r,
        std::size_t const count)
    {
        if (!is_one_core_loop<ExPolicy, IterOrR>(policy, f, count, count))
        {
            return std::nullopt;
        }
        return hpx::util::iterator_range(
            chunk_size_iterator(it_or_r, count, count),
            chunk_size_iterator(
                next_or_subrange(it_or_r, count, 0), count, count, count));
    }

    // The shape get_bulk_iteration_shape_idx gives a loop that
    // is_one_core_loop runs on one core, if it does, else none.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename F,
        typename FwdIter, typename Stride = std::size_t>
    std::optional<hpx::util::iterator_range<
        parallel::util::detail::chunk_size_idx_iterator<FwdIter>>>
    get_one_core_shape_idx(ExPolicy& policy, F const& f, FwdIter begin,
        std::size_t const count, Stride const s = Stride(1))
    {
        // the chunk size get_bulk_iteration_shape_idx gives one chunk
        std::size_t chunk_size = count;
        Stride stride = s;
        if (stride != 1)
        {
            chunk_size = (std::max) (static_cast<std::size_t>(stride),
                (chunk_size + stride - 1) / stride * stride);
        }

        if (!is_one_core_loop<ExPolicy, FwdIter>(policy, f, count, chunk_size))
        {
            return std::nullopt;
        }

        using iterator =
            parallel::util::detail::chunk_size_idx_iterator<FwdIter>;
        return hpx::util::iterator_range(
            iterator(begin, chunk_size, count, 0, 0),
            iterator(parallel::detail::next(begin, count), chunk_size, count,
                count, 0));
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

            if (stride != 1)
            {
                test_chunk_size = (std::max) (static_cast<std::size_t>(stride),
                    (test_chunk_size + stride - 1) / stride * stride);
            }

            // the test chunk must not run past the end of the sequence
            test_chunk_size = (std::min) (count, test_chunk_size);

            add_ready_future_idx(
                workitems, f1, begin, base_idx, test_chunk_size);

            begin = parallel::detail::next(begin, test_chunk_size);

            base_idx += test_chunk_size;
            count -= test_chunk_size;

            return test_chunk_size;
        };

        // note: running the test function will modify 'count'
        auto iteration_duration =
            hpx::execution::experimental::measure_iteration(policy.parameters(),
                policy.executor(),
                hpx::threads::detail::with_task_size_of(test_function, f1),
                count);

        // the test chunk may have covered all elements
        if (count == 0)
        {
            cores = 1;
            auto it = iterator(begin, 1);
            return hpx::util::iterator_range(it, it);
        }

        cores = hpx::execution::experimental::processing_units_count(
            policy.parameters(), policy.executor(), iteration_duration, count);

        std::size_t max_chunks =
            hpx::execution::experimental::maximal_number_of_chunks(
                policy.parameters(), policy.executor(), cores, count);

        FwdIter last = parallel::detail::next(begin, count);

        std::size_t chunk_size =
            hpx::execution::experimental::get_chunk_size(policy.parameters(),
                policy.executor(), iteration_duration, cores, count);

        // make sure, chunk size and max_chunks are consistent
        adjust_chunk_size_and_max_chunks(cores, count, max_chunks, chunk_size);

        if (stride != 1)
        {
            chunk_size = (std::max) (static_cast<std::size_t>(stride),
                (chunk_size + stride - 1) / stride * stride);
        }

        // Report the calculated parameters to the corresponding parameters
        // object.
        hpx::execution::experimental::collect_execution_parameters(
            policy.parameters(), policy.executor(), count, cores, max_chunks,
            chunk_size);

        // update executor with new values
        update_policy_processing_units_count(policy, cores);

        using iterator =
            parallel::util::detail::chunk_size_idx_iterator<FwdIter>;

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

        cores = hpx::execution::experimental::processing_units_count(
            policy.parameters(), policy.executor(), hpx::chrono::null_duration,
            count);

        std::size_t max_chunks =
            hpx::execution::experimental::maximal_number_of_chunks(
                policy.parameters(), policy.executor(), cores, count);

        Stride stride = s;

        // we should not consider more chunks than we have elements
        if (max_chunks != 0)
        {
            max_chunks = (std::min) (max_chunks, count);
        }

        std::size_t base_idx = 0;
        while (count != 0)
        {
            std::size_t chunk_size =
                hpx::execution::experimental::get_chunk_size(
                    policy.parameters(), policy.executor(),
                    hpx::chrono::null_duration, cores, count);

            // make sure, chunk size and max_chunks are consistent
            adjust_chunk_size_and_max_chunks(
                cores, count, max_chunks, chunk_size, true);

            if (stride != 1)
            {
                chunk_size = (std::max) (static_cast<std::size_t>(stride),
                    (chunk_size + stride - 1) / stride * stride);
            }

            // in last chunk, consider only remaining number of elements
            std::size_t chunk = (std::min) (chunk_size, count);

            shape.emplace_back(first, chunk, base_idx);

            // modifies 'chunk'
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
