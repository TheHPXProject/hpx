//  Copyright (c) 2019-2020 ETH Zurich
//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2019 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/pack_traversal.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <exception>
#include <iterator>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::parallel::execution::detail {

    ////////////////////////////////////////////////////////////////////////////
    // The tasks of a hierarchical bulk operation refer to objects on the stack
    // of the thread that launches them. That thread has to wait for all tasks
    // that were launched, also if launching one of them fails or if it is
    // interrupted, before it reports the error.
    class spawned_tasks
    {
    public:
        // the launching thread counts as well, see wait
        explicit spawned_tasks(std::size_t const count)
          : latch_(static_cast<std::ptrdiff_t>(count) + 1)
        {
        }

        // count tasks are done, or were not launched
        void done(std::size_t const count)
        {
            latch_.count_down(static_cast<std::ptrdiff_t>(count));
        }

        // keep the first exception only
        void set_exception(std::exception_ptr ep)
        {
            std::lock_guard<hpx::spinlock> lg(mtx_);
            if (!exception_)
            {
                exception_ = HPX_MOVE(ep);
            }
        }

        // Called once, by the launching thread. No other thread accesses the
        // exception after that.
        void wait()
        {
            latch_.count_down(1);
            wait_for([this]() {
                latch_.wait();
                return true;
            });
        }

        // Call f, which waits for something, until it returns that it is done.
        // An interruption is kept as an exception, and doesn't end the wait.
        template <typename F>
        void wait_for(F&& f)
        {
            bool finished = false;
            while (!finished)
            {
                hpx::detail::try_catch_exception_ptr([&]() { finished = f(); },
                    [&](std::exception_ptr ep) {
                        set_exception(HPX_MOVE(ep));
                    });
            }
        }

        [[nodiscard]] bool has_exception() const noexcept
        {
            return static_cast<bool>(exception_);
        }

        void rethrow()
        {
            if (exception_)
            {
                std::rethrow_exception(HPX_MOVE(exception_));
            }
        }

    private:
        hpx::latch latch_;
        hpx::spinlock mtx_;
        std::exception_ptr exception_;
    };

    ////////////////////////////////////////////////////////////////////////////
    template <typename Launch, typename F, typename S, typename... Ts>
    std::vector<hpx::future<detail::bulk_function_result_t<F, S, Ts...>>>
    hierarchical_bulk_async_execute_helper(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, std::size_t hierarchical_threshold,
        Launch policy, F&& f, S const& shape, Ts&&... ts)
    {
        HPX_ASSERT(pool);

        using result_type = std::vector<
            hpx::future<detail::bulk_function_result_t<F, S, Ts...>>>;

        result_type results;
        std::size_t const size = hpx::util::size(shape);
        results.resize(size);

        auto post_policy = hpx::execution::experimental::with_stacksize(
            policy, threads::thread_stacksize::small_);

        spawned_tasks tasks(size);

        // Launch the tasks running f for the elements of one part, and advance
        // it past them: each element is read only once.
        auto launch_part = [&results, &desc, pool, &ts...](
                               auto const& async_policy, auto& func, auto& it,
                               std::size_t const begin,
                               std::size_t const count) {
            std::for_each_n(
                std::next(results.begin(), begin), count, [&](auto& result) {
                    result =
                        hpx::detail::async_launch_policy_dispatch<Launch>::call(
                            async_policy, desc, pool, func, *it, ts...);
                    ++it;
                });
        };

        std::size_t part_begin = 0;

        hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto it = std::begin(shape);
                for (std::size_t t = 0; t != num_threads; ++t)
                {
                    std::size_t const part_end = ((t + 1) * size) / num_threads;
                    std::size_t const part_size = part_end - part_begin;

                    auto hint = hpx::execution::experimental::get_hint(policy);
                    hint.schedule_hint(
                        static_cast<std::int16_t>(first_thread + t));
                    auto async_policy =
                        hpx::execution::experimental::with_hint(policy, hint);

                    if (hierarchical_threshold != 0 &&
                        part_size > hierarchical_threshold)
                    {
                        // this task only spawns the tasks running f, and it may
                        // run after this iteration has ended, so it needs its
                        // own copy of the policy and of f (copied here, as
                        // MSVC may call terminate if copying f into the lambda
                        // throws)
                        std::decay_t<F> func(f);
                        auto spawn = [&, async_policy, part_begin, part_size,
                                         func = HPX_MOVE(func), it]() mutable {
                            hpx::detail::try_catch_exception_ptr(
                                [&]() {
                                    launch_part(async_policy, func, it,
                                        part_begin, part_size);
                                },
                                [&](std::exception_ptr ep) {
                                    tasks.set_exception(HPX_MOVE(ep));
                                });
                            tasks.done(part_size);
                        };
                        hpx::detail::post_policy_dispatch<Launch>::call(
                            post_policy, desc, pool,
                            hpx::threads::small_task(HPX_MOVE(spawn)));

                        // this part is accounted for, also if advancing throws
                        part_begin = part_end;
                        std::advance(it, part_size);
                    }
                    else
                    {
                        launch_part(async_policy, f, it, part_begin, part_size);
                        tasks.done(part_size);
                        part_begin = part_end;
                    }
                }
                HPX_ASSERT(it == hpx::util::end(shape));
            },
            [&](std::exception_ptr ep) {
                // no task was launched for the remaining parts
                tasks.set_exception(HPX_MOVE(ep));
                tasks.done(size - part_begin);
            });

        tasks.wait();

        if (tasks.has_exception())
        {
            // The caller gets no futures to wait for: f may refer to objects
            // that are gone once the exception is reported. Deferred functions
            // have not started, waiting for them would run them.
            bool const deferred = policy == hpx::launch::deferred;
            for (auto& result : results)
            {
                if (!deferred && result.valid())
                {
                    // wait may return early if this thread is resumed
                    tasks.wait_for([&]() {
                        result.wait();
                        return result.is_ready();
                    });
                }
            }
            tasks.rethrow();
        }

        return results;
    }

    // This specialization avoids creating a future for each of the scheduled
    // tasks. It also avoids an additional allocation by directly returning a
    // hpx::future.
    template <typename Launch, typename F, typename S, typename... Ts>
    decltype(auto) hierarchical_bulk_async_execute_void(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, std::size_t hierarchical_threshold,
        Launch policy, F&& f, S const& shape, Ts&&... ts)
    {
        HPX_ASSERT(pool);

        // This task spawns the tasks running f and waits for them. It runs the
        // last element itself, so it starts on the core of the last part:
        // anywhere else that core would have nothing to run, and another one
        // would have two parts.
        Launch spawn_policy = policy;
        auto hint = hpx::execution::experimental::get_hint(policy);
        if (hint.mode() == hpx::threads::thread_schedule_hint_mode::none)
        {
            hint.schedule_hint(
                static_cast<std::int16_t>(first_thread + num_threads - 1));

            // the caller must not run it while waiting for it
            hint.runs_as_child_mode(hpx::threads::thread_execution_hint::none);
            spawn_policy =
                hpx::execution::experimental::with_hint(policy, hint);
        }

        return hpx::detail::async_launch_policy_dispatch<Launch>::call(
            spawn_policy, desc, pool,
            hpx::threads::small_task([](hpx::threads::thread_description const&
                                             desc,
                                         threads::thread_pool_base* pool,
                                         std::size_t first_thread,
                                         std::size_t num_threads,
                                         std::size_t hierarchical_threshold,
                                         Launch policy, std::decay_t<F> f,
                                         S const& shape,
                                         std::decay_t<Ts>... ts) {
                std::size_t const size = hpx::util::size(shape);

                spawned_tasks tasks(size);

                std::size_t begin = 0;
                auto launch_parts = [&]() {
                    // copying f can fail as well
                    auto wrapped = [&tasks, f](auto&&... args) mutable {
                        // properly handle all exceptions thrown from 'f'
                        hpx::detail::try_catch_exception_ptr(
                            [&]() {
                                HPX_INVOKE(
                                    f, HPX_FORWARD(decltype(args), args)...);
                            },
                            [&](std::exception_ptr ep) {
                                tasks.set_exception(HPX_MOVE(ep));
                            });
                        tasks.done(1);
                    };

                    auto it = std::begin(shape);
                    for (std::size_t t = 0; t != num_threads; ++t)
                    {
                        auto inner_hint =
                            hpx::execution::experimental::get_hint(policy);
                        inner_hint.schedule_hint(
                            static_cast<std::int16_t>(first_thread + t));
                        auto inner_post_policy =
                            hpx::execution::experimental::with_hint(
                                policy, inner_hint);

                        std::size_t const end = ((t + 1) * size) / num_threads;
                        std::size_t const part_size = end - begin;

                        // launcher may be posted and run after this
                        // iteration has ended, so it takes the policy by
                        // value
                        auto launcher = [&, inner_post_policy, wrapped,
                                            part_size,
                                            it](bool direct) mutable {
                            // the tasks of this part that are not launched
                            std::size_t remaining = part_size;
                            hpx::detail::try_catch_exception_ptr(
                                [&]() {
                                    // launch N-1 tasks
                                    auto const last = std::for_each_n(it,
                                        direct ? part_size - 1 : part_size,
                                        [&](auto&& element) {
                                            // each of these tasks runs f once
                                            hpx::detail::post_policy_dispatch<
                                                Launch>::call(inner_post_policy,
                                                desc, pool,
                                                hpx::threads::detail::
                                                    with_task_size_of(
                                                        wrapped, f),
                                                HPX_FORWARD(
                                                    decltype(element), element),
                                                ts...);
                                            --remaining;
                                        });

                                    // execute last task directly, if
                                    // needed (wrapped doesn't throw)
                                    if (direct)
                                    {
                                        HPX_INVOKE(wrapped, *last, ts...);
                                    }
                                },
                                [&](std::exception_ptr ep) {
                                    tasks.set_exception(HPX_MOVE(ep));
                                    tasks.done(remaining);
                                });
                        };

                        // launch a special thread to schedule work for each
                        // core, except the last one (it runs f as well, so it
                        // needs the stack size of policy, and the core)
                        if (t != num_threads - 1 &&
                            hierarchical_threshold != 0 &&
                            part_size > hierarchical_threshold)
                        {
                            hpx::detail::post_policy_dispatch<Launch>::call(
                                inner_post_policy, desc, pool,
                                hpx::threads::small_task(HPX_MOVE(launcher)),
                                true);
                        }
                        else if (part_size != 0)
                        {
                            launcher(t == num_threads - 1);
                        }

                        // this part is accounted for, also if advancing throws
                        begin = end;
                        std::advance(it, part_size);
                    }
                    HPX_ASSERT(it == hpx::util::end(shape));
                };

                hpx::detail::try_catch_exception_ptr(
                    launch_parts, [&](std::exception_ptr ep) {
                        // no task was launched for the remaining parts
                        tasks.set_exception(HPX_MOVE(ep));
                        tasks.done(size - begin);
                    });

                // rethrow any exceptions caught during processing the
                // bulk_execute
                tasks.wait();
                tasks.rethrow();
            }),
            desc, pool, first_thread, num_threads, hierarchical_threshold,
            policy, HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
    }

    template <typename Launch, typename F, typename S, typename... Ts>
    decltype(auto) hierarchical_bulk_sync_execute(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, std::size_t hierarchical_threshold,
        Launch policy, F&& f, S const& shape, Ts&&... ts)
    {
        using result_type = detail::bulk_function_result_t<F, S, Ts...>;
        if constexpr (!std::is_void_v<result_type>)
        {
            return hpx::unwrap(hierarchical_bulk_async_execute_helper(desc,
                pool, first_thread, num_threads, hierarchical_threshold, policy,
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...));
        }
        else
        {
            return hpx::unwrap(hierarchical_bulk_async_execute_void(desc, pool,
                first_thread, num_threads, hierarchical_threshold, policy,
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...));
        }
    }

    template <typename Launch, typename F, typename S, typename... Ts>
    decltype(auto) hierarchical_bulk_sync_execute(
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, std::size_t hierarchical_threshold,
        Launch policy, F&& f, S const& shape, Ts&&... ts)
    {
        hpx::threads::thread_description const desc(
            f, "hierarchical_bulk_sync_execute");

        return hierarchical_bulk_sync_execute(desc, pool, first_thread,
            num_threads, hierarchical_threshold, policy, HPX_FORWARD(F, f),
            shape, HPX_FORWARD(Ts, ts)...);
    }

    template <typename Launch, typename F, typename S, typename... Ts>
    decltype(auto) hierarchical_bulk_async_execute(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, std::size_t hierarchical_threshold,
        Launch policy, F&& f, S const& shape, Ts&&... ts)
    {
        using result_type = detail::bulk_function_result_t<F, S, Ts...>;
        if constexpr (!std::is_void_v<result_type>)
        {
            return hierarchical_bulk_async_execute_helper(desc, pool,
                first_thread, num_threads, hierarchical_threshold, policy,
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }
        else
        {
            return hierarchical_bulk_async_execute_void(desc, pool,
                first_thread, num_threads, hierarchical_threshold, policy,
                HPX_FORWARD(F, f), shape, HPX_FORWARD(Ts, ts)...);
        }
    }

    template <typename Launch, typename F, typename S, typename... Ts>
    decltype(auto) hierarchical_bulk_async_execute(
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, std::size_t hierarchical_threshold,
        Launch policy, F&& f, S const& shape, Ts&&... ts)
    {
        hpx::threads::thread_description const desc(
            f, "hierarchical_bulk_async_execute");

        return hierarchical_bulk_async_execute(desc, pool, first_thread,
            num_threads, hierarchical_threshold, policy, HPX_FORWARD(F, f),
            shape, HPX_FORWARD(Ts, ts)...);
    }

    ////////////////////////////////////////////////////////////////////////////
    template <typename Executor, typename Launch, typename F, typename S,
        typename Future, typename... Ts>
    hpx::future<detail::bulk_then_execute_result_t<F, S, Future, Ts...>>
    hierarchical_bulk_then_execute_helper(Executor&& executor, Launch policy,
        F&& f, S const& shape, Future&& predecessor, Ts&&... ts)
    {
        auto&& func = detail::make_fused_bulk_async_execute_helper(executor,
            HPX_FORWARD(F, f), shape, hpx::make_tuple(HPX_FORWARD(Ts, ts)...));

        // void or std::vector<func_result_type>
        using vector_result_type =
            detail::bulk_then_execute_result_t<F, S, Future, Ts...>;

        // future<vector_result_type>
        using result_future_type = hpx::future<vector_result_type>;

        using shared_state_type =
            hpx::traits::detail::shared_state_ptr_t<vector_result_type>;

        using future_type = std::decay_t<Future>;

        // vector<future<func_result_type>> -> vector<func_result_type>
        shared_state_type p = hpx::lcos::detail::make_continuation_exec_policy<
            vector_result_type>(HPX_FORWARD(Future, predecessor), executor,
            policy,
            [func = HPX_MOVE(func)](
                future_type&& predecessor) mutable -> vector_result_type {
                // use unwrap directly (instead of lazily) to avoid
                // having to pull in dataflow
                return hpx::unwrap(func(HPX_MOVE(predecessor)));
            });

        return hpx::traits::future_access<result_future_type>::create(
            HPX_MOVE(p));
    }
}    // namespace hpx::parallel::execution::detail
