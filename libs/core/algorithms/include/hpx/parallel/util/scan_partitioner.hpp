//  Copyright (c) 2007-2025 Hartmut Kaiser
//  Copyright (c)      2015 Daniel Bourgeois
//  Copyright (c)      2017 Taeguk Kwon
//  Copyright (c)      2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parallel/util/detail/chunk_size.hpp>
#include <hpx/parallel/util/detail/handle_local_exceptions.hpp>
#include <hpx/parallel/util/detail/partitioner_iteration.hpp>
#include <hpx/parallel/util/detail/scoped_executor_parameters.hpp>
#include <hpx/parallel/util/detail/select_partitioner.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/modules/async_local.hpp>
#endif

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <list>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::parallel::util {

    ///////////////////////////////////////////////////////////////////////////
    namespace detail {

        // A job that runs a chunk of count iterations of f1 (step 1) or f3
        // (step 3), which have the size of one iteration, has the size of
        // count calls of f1, or of f3 if f1 has no size. Functions without a
        // size give a job without one.
        HPX_CXX_CORE_EXPORT template <typename Job, typename F1, typename F3>
        [[nodiscard]] auto sized_job(
            Job const& job, F1 const& f1, F3 const& f3, std::size_t const count)
        {
            hpx::threads::task_size size = hpx::threads::bulk_task_size(
                hpx::traits::get_task_size<F1>::call(f1), count);
            if (size == hpx::threads::task_size::unknown)
            {
                size = hpx::threads::bulk_task_size(
                    hpx::traits::get_task_size<F3>::call(f3), count);
            }
            return hpx::threads::detail::with_task_size(job, size);
        }

        ///////////////////////////////////////////////////////////////////////
        // The static partitioner runs the three steps of the scan as one
        // graph of dependent jobs (see bulk_sync_execute_dependent): step 1
        // runs f1 on each chunk, step 2 combines the results of step 1 in
        // order with f2, and step 3 runs f3 on each chunk with the combined
        // results of the chunks before it.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename R,
            typename Result1, typename Result2,
            typename Handler = detail::handle_local_exceptions<ExPolicy>>
        struct scan_static_partitioner
        {
            using parameters_type = typename ExPolicy::executor_parameters_type;
            using executor_type = typename ExPolicy::executor_type;

            using scoped_executor_parameters =
                detail::scoped_executor_parameters_ref<parameters_type,
                    executor_type>;

            using handle_local_exceptions = Handler;

            // A loop that runs on one core, as one chunk, runs its steps
            // through the executor of the policy it is given, which needs
            // neither a copy of it nor its executor rebound to the core (see
            // is_one_core_loop), as the other partitioners do. Other loops
            // get their shape on a copy of the policy.
            template <typename ExPolicy_, typename FwdIter, typename T,
                typename F1, typename F2, typename F3, typename F4>
            static R call(ExPolicy_&& policy, FwdIter first, std::size_t count,
                T&& init, F1&& f1, F2&& f2, F3&& f3, F4&& f4)
            {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
                if constexpr (may_run_on_one_core_v<std::decay_t<ExPolicy_>,
                                  void>)
                {
                    if (detail::get_one_core_shape(policy, f1, first, count))
                    {
                        std::vector<Result1> results;
                        try
                        {
                            run_one_chunk(policy, first, count, results,
                                HPX_FORWARD(T, init), HPX_FORWARD(F1, f1), f2,
                                HPX_FORWARD(F3, f3));
                        }
                        catch (...)
                        {
                            // rethrow either bad_alloc or exception_list
                            handle_local_exceptions::call(
                                std::current_exception());
                        }
                        return reduce(HPX_MOVE(results),
                            std::list<std::exception_ptr>(),
                            HPX_FORWARD(F4, f4));
                    }
                }
#endif
                return call_shaped(
                    std::decay_t<ExPolicy_>(HPX_FORWARD(ExPolicy_, policy)),
                    first, count, HPX_FORWARD(T, init), HPX_FORWARD(F1, f1),
                    HPX_FORWARD(F2, f2), HPX_FORWARD(F3, f3),
                    HPX_FORWARD(F4, f4));
            }

        private:
            // Runs a step on a chunk, in a function that must not be inlined.
            //
            // Why: without it, the loop over the elements is inlined into
            // run_one_chunk and from there into the algorithm. That code also
            // calls other functions, and GCC 14 then allocates the registers
            // badly: it keeps the running sum of a floating point scan in an
            // integer register and moves it to a floating point register and
            // back for each element. This made scans of float and double on
            // one core up to 3.5 times slower. In a function of its own the
            // loop gets its registers to itself, for the cost of one call per
            // step.
            //
            // The step is taken by value, as each job of the graph runs its
            // own copy as well.
            template <typename F, typename... Args>
            HPX_NOINLINE static auto run_step(F step, Args const&... args)
            {
                return HPX_INVOKE(step, args...);
            }

            // Runs the steps of a loop of a single chunk on the calling
            // thread, one after the other, leaving init and the combined
            // result of the chunk in results. A step 1 that also takes a
            // start value scans the chunk from the initial value, so that
            // step 3, a second pass over the chunk, isn't needed.
            template <typename ExPolicy_, typename FwdIter, typename T,
                typename F1, typename F2, typename F3>
            static void run_one_chunk(ExPolicy_& policy, FwdIter first,
                std::size_t count, std::vector<Result1>& results, T&& init,
                F1&& f1, F2& f2, F3&& f3)
            {
                // Each step runs through the executor as a function returning
                // void, which every executor runs (the fork_join_executor runs
                // only those); its result is kept on the calling thread.
                auto const run = [&]<typename F>(F&& f, auto const&... args) {
                    using result_type = std::invoke_result_t<std::decay_t<F>&,
                        decltype(args)...>;
                    if constexpr (std::is_void_v<result_type>)
                    {
                        execution::sync_execute(policy.executor(),
                            [&]() { run_step(HPX_FORWARD(F, f), args...); });
                    }
                    else
                    {
                        std::optional<result_type> result;
                        execution::sync_execute(policy.executor(), [&]() {
                            result.emplace(
                                run_step(HPX_FORWARD(F, f), args...));
                        });
                        return HPX_MOVE(*result);
                    }
                };

                results.reserve(2);
                results.push_back(HPX_FORWARD(T, init));

                if constexpr (std::is_void_v<Result2> &&
                    hpx::is_invocable_v<F1&, FwdIter const&, std::size_t,
                        Result1 const&>)
                {
                    results.push_back(
                        run(HPX_FORWARD(F1, f1), first, count, results[0]));
                }
                else
                {
                    Result1 const part = run(HPX_FORWARD(F1, f1), first, count);
                    results.push_back(
                        static_cast<Result1>(HPX_INVOKE(f2, results[0], part)));

                    // as in the graph, the results of f3 are not passed on
                    (void) run(HPX_FORWARD(F3, f3), first, count, results[0]);
                }
            }

            template <typename ExPolicy_, typename FwdIter, typename T,
                typename F1, typename F2, typename F3, typename F4>
            static R call_shaped([[maybe_unused]] ExPolicy_ policy,
                [[maybe_unused]] FwdIter first,
                [[maybe_unused]] std::size_t count, [[maybe_unused]] T&& init,
                [[maybe_unused]] F1&& f1, [[maybe_unused]] F2&& f2,
                [[maybe_unused]] F3&& f3, [[maybe_unused]] F4&& f4)
            {
#if defined(HPX_COMPUTE_DEVICE_CODE)
                HPX_ASSERT(false);
                return R();
#else
                // inform parameter traits
                scoped_executor_parameters scoped_params(
                    policy.parameters(), policy.executor());

                // init, the result of f1 of the timed chunk (if any), and the
                // results of f1 of the chunks; step 2 replaces each with the
                // combined results up to it
                std::vector<Result1> results;
                std::list<std::exception_ptr> errors;
                try
                {
                    HPX_ASSERT(count > 0);
                    FwdIter const first_ = first;
                    std::size_t const count_ = count;

                    // The shape of the loop, as the other partitioners get
                    // it: parameters that time a first chunk (see
                    // invokes_testing_function) run it here, timed holds its
                    // result of f1; all others are asked whether the loop
                    // runs on one core (runs_on_one_core) before the cores
                    // and the chunk size.
                    namespace ex = hpx::execution::experimental;
                    std::vector<hpx::future<Result1>> timed;
                    std::size_t cores = 1;
                    auto shape = [&] {
                        if constexpr (ex::extract_has_variable_chunk_size_v<
                                          parameters_type>)
                        {
                            return detail::get_bulk_iteration_shape_variable(
                                policy, first, count, cores);
                        }
                        else if constexpr (
                            ex::extract_invokes_testing_function_v<
                                parameters_type>)
                        {
                            return detail::get_bulk_iteration_shape(
                                policy, timed, f1, first, count, cores);
                        }
                        else
                        {
                            return detail::get_bulk_iteration_shape(
                                policy, f1, first, count, cores);
                        }
                    }();

                    std::vector<hpx::tuple<FwdIter, std::size_t>> const chunks(
                        std::begin(shape), std::end(shape));
                    auto const size = static_cast<std::uint32_t>(chunks.size());
                    std::uint32_t const timed_chunks = timed.empty() ? 0 : 1;
                    HPX_ASSERT(timed_chunks == 0 || count_ > count);

                    // Run a loop of a single chunk (and no timed chunk) on the
                    // calling thread, as the other partitioners do: the steps
                    // run one after the other anyway, and the elements stay in
                    // the caches of the core that called the algorithm (see
                    // run_one_chunk).
                    if constexpr (may_run_on_one_core_v<std::decay_t<ExPolicy_>,
                                      void>)
                    {
                        if (size == 1 && timed_chunks == 0)
                        {
                            run_one_chunk(policy, hpx::get<0>(chunks[0]),
                                hpx::get<1>(chunks[0]), results,
                                HPX_FORWARD(T, init), HPX_FORWARD(F1, f1), f2,
                                HPX_FORWARD(F3, f3));

                            scoped_params.mark_end_of_scheduling();
                            return reduce(HPX_MOVE(results), HPX_MOVE(errors),
                                HPX_FORWARD(F4, f4));
                        }
                    }

                    // The jobs of step 1 write their results concurrently,
                    // so a bool is kept in a byte of its own, not in a bit
                    // of a std::vector<bool> (see partitioner_result_t).
                    using part_type = detail::partitioner_result_t<Result1>;
                    std::vector<part_type> parts(size + timed_chunks + 1);
                    parts[0] = static_cast<part_type>(HPX_FORWARD(T, init));
                    // only parameters that time a first chunk fill timed
                    if constexpr (ex::extract_invokes_testing_function_v<
                                      parameters_type>)
                    {
                        if (timed_chunks != 0)
                        {
                            parts[1] =
                                static_cast<part_type>(timed.front().get());
                        }
                    }

                    // Step 1 also runs f3 of the timed chunk, which starts
                    // from init, the result of no chunk before it. If the
                    // timed chunk covered all elements, there is no step 3 (a
                    // node needs at least one job).
                    hpx::execution::experimental::dependency_graph graph;
                    graph.reserve(3, 2);
                    auto const step1 = graph.add_node(size + timed_chunks, {});
                    auto const step2 = graph.add_node(1, {step1});
                    if (size != 0)
                    {
                        graph.add_node(size, {step2});
                    }
                    graph.finish();

                    // Each job runs its own copy of f1 or f3, as a task per
                    // chunk did.
                    auto run_job = [&](std::uint32_t const job) {
                        if (job < size)
                        {
                            auto f = f1;
                            parts[timed_chunks + 1 + job] =
                                static_cast<part_type>(
                                    HPX_INVOKE(f, hpx::get<0>(chunks[job]),
                                        hpx::get<1>(chunks[job])));
                        }
                        else if (job < size + timed_chunks)
                        {
                            auto f = f3;
                            HPX_INVOKE(f, first_, count_ - count,
                                static_cast<Result1 const&>(parts[0]));
                        }
                        else if (job == size + timed_chunks)
                        {
                            for (std::size_t i = 1; i != parts.size(); ++i)
                            {
                                parts[i] = static_cast<part_type>(
                                    static_cast<Result1>(HPX_INVOKE(f2,
                                        static_cast<Result1 const&>(
                                            parts[i - 1]),
                                        static_cast<Result1 const&>(
                                            parts[i]))));
                            }
                        }
                        else
                        {
                            std::size_t const chunk =
                                job - size - timed_chunks - 1;
                            auto f = f3;
                            HPX_INVOKE(f, hpx::get<0>(chunks[chunk]),
                                hpx::get<1>(chunks[chunk]),
                                static_cast<Result1 const&>(
                                    parts[timed_chunks + chunk]));
                        }
                    };

                    // A job runs a chunk with f1 or f3, or step 2: the
                    // threads that run the jobs get the size of a chunk of f1
                    // or f3 (the chunks have the same size, but for the last).
                    std::size_t const chunk_count =
                        size != 0 ? hpx::get<1>(chunks[0]) : count_ - count;
                    execution::bulk_sync_execute_dependent(policy.executor(),
                        detail::sized_job(run_job, f1, f3, chunk_count), graph);

                    scoped_params.mark_end_of_scheduling();

                    if constexpr (std::is_same_v<part_type, Result1>)
                    {
                        results = HPX_MOVE(parts);
                    }
                    else
                    {
                        results.assign(parts.begin(), parts.end());
                    }
                }
                catch (hpx::exception_list const& e)
                {
                    // the exceptions of the jobs
                    for (std::exception_ptr const& error : e)
                    {
                        handle_local_exceptions::call(error, errors);
                    }
                }
                catch (...)
                {
                    handle_local_exceptions::call(
                        std::current_exception(), errors);
                }
                return reduce(
                    HPX_MOVE(results), HPX_MOVE(errors), HPX_FORWARD(F4, f4));
#endif
            }

            template <typename F>
            static R reduce([[maybe_unused]] std::vector<Result1>&& results,
                [[maybe_unused]] std::list<std::exception_ptr>&& errors,
                [[maybe_unused]] F&& f)
            {
#if defined(HPX_COMPUTE_DEVICE_CODE)
                HPX_ASSERT(false);
                return R();
#else
                // rethrow the exceptions of the jobs
                handle_local_exceptions::call(errors);

                try
                {
                    // the steps run as one operation, there are no futures
                    // of step 3
                    return f(
                        HPX_MOVE(results), std::vector<hpx::future<Result2>>());
                }
                catch (...)
                {
                    // rethrow either bad_alloc or exception_list
                    handle_local_exceptions::call(std::current_exception());
                }

                HPX_UNREACHABLE;    //-V779
#endif
            }
        };

        ///////////////////////////////////////////////////////////////////////
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename R,
            typename Result1, typename Result2,
            typename Handler = detail::handle_local_exceptions<ExPolicy>>
        struct scan_task_static_partitioner
        {
            template <typename ExPolicy_, typename FwdIter, typename T,
                typename F1, typename F2, typename F3, typename F4>
            static hpx::future<R> call(ExPolicy_&& policy, FwdIter first,
                std::size_t count, T&& init, F1&& f1, F2&& f2, F3&& f3, F4&& f4)
            {
                return execution::async_execute(policy.executor(),
                    [first, count, policy, init = HPX_FORWARD(T, init),
                        f1 = HPX_FORWARD(F1, f1), f2 = HPX_FORWARD(F2, f2),
                        f3 = HPX_FORWARD(F3, f3),
                        f4 = HPX_FORWARD(F4, f4)]() mutable -> R {
                        using partitioner_type =
                            scan_static_partitioner<ExPolicy, R, Result1,
                                Result2, Handler>;
                        return partitioner_type::call(policy, first, count,
                            HPX_MOVE(init), f1, f2, f3, f4);
                    });
            }
        };

        ///////////////////////////////////////////////////////////////////////
        // Scheduler executors return senders instead of futures. Run both
        // parallel scan phases as bulk sender operations and calculate the
        // inter-partition prefixes between them.
        HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename R,
            typename Result1, typename Result2,
            typename Handler = detail::handle_local_exceptions<ExPolicy>>
        struct scan_scheduler_partitioner
        {
            using handle_local_exceptions = Handler;

            static std::exception_ptr transform_exception(
                std::exception_ptr error) noexcept
            {
                return hpx::detail::try_catch_exception_ptr(
                    [&]() -> std::exception_ptr {
                        handle_local_exceptions::call(HPX_MOVE(error));
                        HPX_UNREACHABLE;
                    },
                    [](std::exception_ptr transformed) -> std::exception_ptr {
                        return transformed;
                    });
            }

            struct error_handler
            {
                auto operator()(std::exception_ptr error) const
                {
                    namespace ex = hpx::execution::experimental;
                    return ex::just_error(transform_exception(HPX_MOVE(error)));
                }

                template <typename Error>
                    requires(!std::is_same_v<std::decay_t<Error>,
                        std::exception_ptr>)
                auto operator()(Error&& error) const
                {
                    namespace ex = hpx::execution::experimental;
                    return ex::just_error(HPX_FORWARD(Error, error));
                }
            };

            template <typename FwdIter>
            using chunk_type = hpx::tuple<std::size_t, FwdIter, std::size_t>;

            template <typename FwdIter>
            using final_chunk_type = hpx::tuple<FwdIter, std::size_t, Result1>;

            template <typename ExPolicy_, typename FwdIter, typename F1,
                typename F2, typename F3, typename F4>
            static auto make_scan_sender(ExPolicy_ policy, FwdIter first,
                std::size_t count, std::optional<Result1> init, F1 f1, F2 f2,
                F3 f3, F4 f4)
            {
                namespace ex = hpx::execution::experimental;
                using parameters_type =
                    typename ExPolicy_::executor_parameters_type;
                using executor_type = typename ExPolicy_::executor_type;
                using scoped_executor_parameters =
                    detail::scoped_executor_parameters<parameters_type,
                        executor_type>;

                auto scoped_params =
                    std::make_shared<scoped_executor_parameters>(
                        policy.parameters(), policy.executor());

                // The shape helpers overwrite cores with the executor's
                // processing-unit count before calculating the chunk size.
                std::size_t cores = 1;
                auto shape = [&]() {
                    if constexpr (hpx::execution::experimental::
                                      extract_has_variable_chunk_size_v<
                                          parameters_type>)
                    {
                        return detail::get_bulk_iteration_shape_variable(
                            policy, first, count, cores);
                    }
                    else
                    {
                        return detail::get_bulk_iteration_shape(
                            policy, f1, first, count, cores);
                    }
                }();

                std::vector<chunk_type<FwdIter>> chunks;
                chunks.reserve(hpx::util::size(shape));
                for (auto const& chunk : shape)
                {
                    chunks.emplace_back(
                        chunks.size(), hpx::get<0>(chunk), hpx::get<1>(chunk));
                }

                auto partial_results =
                    std::make_shared<std::vector<std::optional<Result1>>>(
                        chunks.size());
                auto exec = policy.executor();
                auto first_step = execution::bulk_async_execute(
                    exec,
                    [f1 = HPX_MOVE(f1), partial_results](
                        chunk_type<FwdIter> const& chunk) mutable {
                        // Bulk execution can share this callable across chunks.
                        // Each scan step needs its own mutable function state.
                        auto f1_copy = f1;
                        (*partial_results)[hpx::get<0>(chunk)].emplace(
                            HPX_INVOKE(f1_copy, hpx::get<1>(chunk),
                                hpx::get<2>(chunk)));
                    },
                    chunks);

                return ex::let_value(HPX_MOVE(first_step),
                    [exec = HPX_MOVE(exec), chunks = HPX_MOVE(chunks),
                        scoped_params = HPX_MOVE(scoped_params),
                        partial_results = HPX_MOVE(partial_results),
                        init = HPX_MOVE(init), f2 = HPX_MOVE(f2),
                        f3 = HPX_MOVE(f3), f4 = HPX_MOVE(f4)]() mutable {
                        std::vector<Result1> scan_results;
                        scan_results.reserve(partial_results->size() + 1);

                        if (init.has_value())
                        {
                            Result1 result = HPX_MOVE(*init);
                            scan_results.push_back(result);
                            for (auto& partial_result : *partial_results)
                            {
                                HPX_ASSERT(partial_result.has_value());
                                result = static_cast<Result1>(
                                    HPX_INVOKE(f2, result, *partial_result));
                                scan_results.push_back(result);
                            }
                        }
                        else
                        {
                            HPX_ASSERT(partial_results->empty());
                        }

                        std::vector<final_chunk_type<FwdIter>> final_chunks;
                        final_chunks.reserve(chunks.size());
                        for (std::size_t i = 0; i != chunks.size(); ++i)
                        {
                            final_chunks.emplace_back(hpx::get<1>(chunks[i]),
                                hpx::get<2>(chunks[i]), scan_results[i]);
                        }

                        auto final_step = execution::bulk_async_execute(
                            exec,
                            [f3 = HPX_MOVE(f3)](final_chunk_type<FwdIter> const&
                                    chunk) mutable {
                                auto f3_copy = f3;
                                HPX_INVOKE(f3_copy, hpx::get<0>(chunk),
                                    hpx::get<1>(chunk), hpx::get<2>(chunk));
                            },
                            final_chunks);

                        return ex::then(HPX_MOVE(final_step),
                            [f4 = HPX_MOVE(f4),
                                scoped_params = HPX_MOVE(scoped_params),
                                scan_results =
                                    HPX_MOVE(scan_results)]() mutable -> R {
                                scoped_params->mark_end_of_scheduling();
                                std::vector<hpx::future<Result2>> data;
                                if constexpr (std::is_void_v<R>)
                                {
                                    HPX_INVOKE(f4, HPX_MOVE(scan_results),
                                        HPX_MOVE(data));
                                    return;
                                }
                                else
                                {
                                    return HPX_INVOKE(f4,
                                        HPX_MOVE(scan_results), HPX_MOVE(data));
                                }
                            });
                    });
            }

            template <typename ExPolicy_, typename FwdIter,
                typename Initializer, typename F1, typename F2, typename F3,
                typename F4>
            struct scan_sender_factory
            {
                std::decay_t<ExPolicy_> policy;
                FwdIter first;
                std::size_t count;
                std::decay_t<Initializer> init;
                std::decay_t<F1> f1;
                std::decay_t<F2> f2;
                std::decay_t<F3> f3;
                std::decay_t<F4> f4;

                auto operator()()
                {
                    return make_scan_sender(HPX_MOVE(policy), first, count,
                        HPX_INVOKE(init), HPX_MOVE(f1), HPX_MOVE(f2),
                        HPX_MOVE(f3), HPX_MOVE(f4));
                }
            };

            template <typename ExPolicy_, typename FwdIter,
                typename Initializer, typename F1, typename F2, typename F3,
                typename F4>
            static decltype(auto) call_with_initializer(ExPolicy_&& policy,
                FwdIter first, std::size_t count, Initializer&& init, F1&& f1,
                F2&& f2, F3&& f3, F4&& f4)
            {
                namespace ex = hpx::execution::experimental;
                static_assert(std::is_void_v<Result2>,
                    "scheduler scan partitioning does not produce futures "
                    "from the final scan phase");

                auto sched = policy.executor().sched();
                auto operation = ex::let_value(ex::schedule(sched),
                    scan_sender_factory<ExPolicy_, FwdIter, Initializer, F1, F2,
                        F3, F4>{HPX_FORWARD(ExPolicy_, policy), first, count,
                        HPX_FORWARD(Initializer, init), HPX_FORWARD(F1, f1),
                        HPX_FORWARD(F2, f2), HPX_FORWARD(F3, f3),
                        HPX_FORWARD(F4, f4)});

                return ex::let_error(HPX_MOVE(operation), error_handler{});
            }

            template <typename ExPolicy_, typename FwdIter, typename F1,
                typename F2, typename F3, typename F4>
            static decltype(auto) call_optional(ExPolicy_&& policy,
                FwdIter first, std::size_t count, std::optional<Result1> init,
                F1&& f1, F2&& f2, F3&& f3, F4&& f4)
            {
                return call_with_initializer(
                    HPX_FORWARD(ExPolicy_, policy), first, count,
                    [init = HPX_MOVE(init)]() mutable {
                        return HPX_MOVE(init);
                    },
                    HPX_FORWARD(F1, f1), HPX_FORWARD(F2, f2),
                    HPX_FORWARD(F3, f3), HPX_FORWARD(F4, f4));
            }

            template <typename ExPolicy_, typename FwdIter, typename T,
                typename F1, typename F2, typename F3, typename F4>
            static decltype(auto) call(ExPolicy_&& policy, FwdIter first,
                std::size_t count, T&& init, F1&& f1, F2&& f2, F3&& f3, F4&& f4)
            {
                return call_optional(HPX_FORWARD(ExPolicy_, policy), first,
                    count,
                    std::optional<Result1>(std::in_place, HPX_FORWARD(T, init)),
                    HPX_FORWARD(F1, f1), HPX_FORWARD(F2, f2),
                    HPX_FORWARD(F3, f3), HPX_FORWARD(F4, f4));
            }
        };
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    // ExPolicy:    execution policy
    // R:           overall result type
    // Result1:     intermediate result type of first and second step
    // Result2:     intermediate result of the third step
    // Handler:     what happens to the exceptions thrown by the parts
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename R = void,
        typename Result1 = R, typename Result2 = void,
        typename Handler =
            detail::handle_local_exceptions<std::decay_t<ExPolicy>>>
    struct scan_partitioner
      : std::conditional_t<
            hpx::execution_policy_has_scheduler_executor_v<ExPolicy>,
            detail::scan_scheduler_partitioner<std::decay_t<ExPolicy>, R,
                Result1, Result2, Handler>,
            typename detail::select_partitioner<std::decay_t<ExPolicy>,
                detail::scan_static_partitioner,
                detail::scan_task_static_partitioner>::template apply<R,
                Result1, Result2, Handler>>
    {
    };
}    // namespace hpx::parallel::util
