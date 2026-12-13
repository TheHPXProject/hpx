//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/executors/detail/bulk_invoke_helper.hpp>
#include <hpx/executors/detail/dependent_jobs_layout.hpp>
#include <hpx/executors/detail/index_queue_spawning_base.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/memory.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <exception>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parallel::execution::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The jobs of a plain bulk operation: the elements of a shape in chunks,
    // a job for each chunk, on a per_worker_graph. Result is the result type
    // of the bulk function: void, or the type of the elements of the vector
    // the operation returns.
    template <typename Result, typename Shape>
    struct chunked_shape_jobs
    {
        using graph_type = per_worker_graph;
        using result_type = std::conditional_t<std::is_void_v<Result>, void,
            std::vector<Result>>;
        static constexpr bool returns_void = std::is_void_v<Result>;

        explicit chunked_shape_jobs(Shape const& shape)
          : shape(shape)
        {
        }

        // A chunk size for the given number of worker threads: at least 32
        // chunks for each.
        static constexpr std::uint32_t get_chunk_size(
            std::uint32_t const n, std::uint32_t const num_threads) noexcept
        {
            std::uint32_t chunk_size = 1;
            std::uint32_t upper_bound = num_threads << 5;
            while (upper_bound < n)
            {
                chunk_size <<= 1;
                upper_bound <<= 1;
            }
            return chunk_size;
        }

        // The number of jobs, for the given number of worker threads.
        std::uint32_t count_jobs(std::uint32_t const num_threads)
        {
            HPX_ASSERT_MSG(hpx::util::size(shape) <=
                    static_cast<std::size_t>(
                        (std::numeric_limits<std::uint32_t>::max)()),
                "index_queue_bulk_execute: shapes larger than UINT32_MAX "
                "are not supported");

            size = static_cast<std::uint32_t>(hpx::util::size(shape));
            chunk_size = get_chunk_size(size, num_threads);
            if constexpr (!returns_void)
            {
                // make room for generated results
                results.resize(size);
            }
            return (size + chunk_size - 1) / chunk_size;
        }

        // The graph, for the worker threads that run the operation.
        void make_graph(std::uint32_t const jobs, std::uint32_t const workers,
            bool const breadth_first) noexcept
        {
            graph = per_worker_graph(jobs, workers, breadth_first);
        }

        // Run the elements of the chunk of a job.
        template <typename F, typename Tuple>
        void run(F& f, Tuple& ts, std::uint32_t const job)
        {
            using index_pack_type = hpx::detail::fused_index_pack_t<Tuple>;

            std::uint32_t const i_begin = graph.chunk_of(job) * chunk_size;
            std::uint32_t const i_end = (std::min) (i_begin + chunk_size, size);

            auto it = std::next(hpx::util::begin(shape), i_begin);
            for (std::uint32_t i = i_begin; i != i_end; (void) ++it, ++i)
            {
                if constexpr (returns_void)
                {
                    hpx::execution::experimental::detail::bulk_invoke_helper(
                        index_pack_type{}, f, *it, ts);
                }
                else
                {
                    results[i] = hpx::execution::experimental::detail::
                        bulk_invoke_helper(index_pack_type{}, f, *it, ts);
                }
            }
        }

        // About the number of calls of the bulk function a worker makes.
        std::size_t calls_per_worker(std::uint32_t const workers) const noexcept
        {
            return workers == 0 ? size : (size + workers - 1) / workers;
        }

        auto take_result() noexcept
        {
            if constexpr (returns_void)
            {
                return hpx::util::unused;
            }
            else
            {
                return HPX_MOVE(results);
            }
        }

        Shape shape;
        graph_type graph;
        std::uint32_t size = 0;
        std::uint32_t chunk_size = 0;
        HPX_NO_UNIQUE_ADDRESS std::conditional_t<returns_void,
            hpx::util::unused_type, std::vector<Result>>
            results;
    };

    ///////////////////////////////////////////////////////////////////////////
    // The jobs of a dependent bulk operation: the jobs of a static job graph,
    // f(job, ts...) for each.
    template <typename Graph>
    struct graph_jobs
    {
        using graph_type = Graph;
        using result_type = void;

        explicit graph_jobs(Graph const& graph) noexcept
          : graph(graph)
        {
            HPX_ASSERT(graph.finished());
        }

        std::uint32_t count_jobs(std::uint32_t) const noexcept
        {
            return graph.jobs();
        }

        static constexpr void make_graph(
            std::uint32_t, std::uint32_t, bool) noexcept
        {
        }

        template <typename F, typename Tuple>
        static void run(F& f, Tuple& ts, std::uint32_t const job)
        {
            using index_pack_type = hpx::detail::fused_index_pack_t<Tuple>;
            hpx::execution::experimental::detail::bulk_invoke_helper(
                index_pack_type{}, f, job, ts);
        }

        std::size_t calls_per_worker(std::uint32_t const workers) const noexcept
        {
            std::size_t const jobs = graph.jobs();
            return workers == 0 ? jobs : (jobs + workers - 1) / workers;
        }

        static constexpr hpx::util::unused_type take_result() noexcept
        {
            return hpx::util::unused;
        }

        Graph const& graph;
    };

    ///////////////////////////////////////////////////////////////////////////
    // The task of one worker thread: it runs the jobs of one entry after the
    // other (see index_queue_jobs_state). When it finds no ready entry it
    // returns, unless one of its own entries became ready meanwhile.
    template <typename SharedState>
    struct index_queue_jobs_task
      : index_queue_worker<index_queue_jobs_task<SharedState>, SharedState>
    {
        using base_type =
            index_queue_worker<index_queue_jobs_task<SharedState>, SharedState>;

        index_queue_jobs_task(hpx::intrusive_ptr<SharedState> state,
            std::uint32_t const worker_thread, bool const reverse_placement,
            bool const allow_stealing) noexcept
          : base_type{HPX_MOVE(state), worker_thread, reverse_placement,
                allow_stealing}
        {
        }

        template <hpx::concurrency::detail::queue_end>
        void do_work(std::uint32_t& done) const
        {
            auto& state = *this->state;
            auto& layout = state.layout;
            std::uint32_t const self = this->worker_thread;

            // A worker that starts after all jobs are done has nothing to do.
            if (state.work_remaining.data_.load(std::memory_order_acquire) == 0)
            {
                state.deactivate(self);
                return;
            }

            // The next job of this worker: from its current entry, else from
            // the next ready entry it finds.
            typename SharedState::layout_type::position p;
            auto const next_job = [&]() -> hpx::optional<std::uint32_t> {
                while (true)
                {
                    if (auto const job = layout.pop(p))
                    {
                        return job;
                    }
                    done += state.leave(p, self);

                    if (auto const found = layout.find_entry(self,
                            this->allow_stealing ||
                                state.steal_all.load(
                                    std::memory_order_relaxed)))
                    {
                        SharedState::layout_type::enter(
                            p, *found, this->reverse_placement);
                        continue;
                    }

                    if (!state.stay_active(self))
                    {
                        return {};
                    }
                }
            };

            // A worker that finds no job doesn't copy the function and its
            // arguments.
            auto job = next_job();
            if (!job)
            {
                return;
            }

            // explicitly copy function (object) and arguments; if that
            // throws, the job taken is skipped and released
            auto copies = [&] {
                try
                {
                    return hpx::tuple<std::decay_t<decltype(state.f)>,
                        std::decay_t<decltype(state.ts)>>(state.f, state.ts);
                }
                catch (...)
                {
                    // skip the other jobs before the taken ones are
                    // released, as run_job does: a successor released
                    // here must not run
                    state.skip_jobs.store(true, std::memory_order_relaxed);
                    layout.take_rest(p);
                    done += state.leave(p, self);
                    throw;
                }
            }();
            auto& f = hpx::get<0>(copies);
            auto& ts = hpx::get<1>(copies);

            do
            {
                state.run_job(f, ts, p, *job);
            } while ((job = next_job()));
        }

        // Copying the function or its arguments threw: the jobs aren't run,
        // and the jobs of this worker are counted as done.
        template <hpx::concurrency::detail::queue_end>
        void skip_work(std::uint32_t&) const noexcept
        {
            this->state->skip_queues(
                this->worker_thread, this->worker_thread + 1);
        }
    };

    ////////////////////////////////////////////////////////////////////////////
    // The state of a bulk operation over the jobs of a static job graph: a job
    // runs once all jobs of the nodes its node waits for have finished. It is
    // the shared state of the returned future. Jobs is chunked_shape_jobs for
    // a plain bulk operation (a graph of one node per worker thread) or
    // graph_jobs for a dependent one.
    //
    // The jobs are laid out over the worker threads when the operation
    // starts (see dependent_jobs_layout), and nothing is pushed while it
    // runs. A worker that finds no ready entry returns; a worker that
    // releases a node wakes the workers that own its entries and don't run.
    //
    // After an exception the jobs that haven't started are not run: the rest
    // of each entry is taken at once and counted as done, and its node
    // releases its successors as before, so that the operation completes and
    // reports the exception (all exceptions thrown until then).
    template <bool Sync, typename Launch, typename Jobs, typename F,
        typename... Ts>
    struct index_queue_jobs_state final
      : index_queue_spawning_base<
            index_queue_jobs_state<Sync, Launch, Jobs, F, Ts...>, Sync, Launch,
            std::conditional_t<std::is_void_v<typename Jobs::result_type>,
                lcos::detail::future_data<void>,
                lcos::detail::future_data_base<typename Jobs::result_type>>>
    {
    private:
        using base_type = index_queue_spawning_base<index_queue_jobs_state,
            Sync, Launch,
            std::conditional_t<std::is_void_v<typename Jobs::result_type>,
                lcos::detail::future_data<void>,
                lcos::detail::future_data_base<typename Jobs::result_type>>>;
        using task_type = index_queue_jobs_task<index_queue_jobs_state>;

        friend base_type;
        friend task_type;

    public:
        using layout_type = dependent_jobs_layout<typename Jobs::graph_type>;

    private:
        static constexpr std::uint32_t no_entry = layout_type::no_entry;

        // The hooks for index_queue_spawning_base
        task_type make_task(std::uint32_t const worker_thread,
            bool const reverse_placement_, bool const allow_stealing_)
        {
            return {hpx::intrusive_ptr<index_queue_jobs_state>(this, false),
                worker_thread, reverse_placement_, allow_stealing_};
        }

        // Only the workers that own entries of roots get a task at the start
        // (the entries are in level order).
        bool has_work(std::uint32_t const worker_thread) const noexcept
        {
            return layout.has_root_entry(worker_thread);
        }

        // The given worker threads have no task. The jobs aren't run any more
        // (an exception has been stored): this thread takes every entry that
        // is ready, counts its jobs as done, and releases their nodes, until
        // nothing is ready. The workers that run take the entries their own
        // releases make ready.
        void skip_queues(
            std::uint32_t worker_thread, std::uint32_t const end) noexcept
        {
            skip_jobs.store(true, std::memory_order_relaxed);
            steal_all.store(true, std::memory_order_relaxed);

            for (; worker_thread != end; ++worker_thread)
            {
                deactivate(worker_thread);
            }

            std::uint32_t skipped = 0;
            typename layout_type::position p;
            while (auto const found = layout.find_entry(no_entry, true))
            {
                layout_type::enter(p, *found);
                layout.take_rest(p);
                skipped += leave(p, no_entry);
            }
            this->finish_work(skipped);
        }

        void set_result() noexcept
        {
            this->set_data(jobs.take_result());
        }

        // Run a job, unless an exception was thrown before: then take the
        // rest of the entry as well, without running it.
        template <typename F_, typename Tuple>
        void run_job(F_& f_, Tuple& ts_, typename layout_type::position& p,
            std::uint32_t const job) noexcept
        {
            if (skip_jobs.load(std::memory_order_relaxed))
            {
                layout.take_rest(p);
                return;
            }

            try
            {
                HPX_TRACING_MARK_EVENT("do_work_job");
                jobs.run(f_, ts_, job);
            }
            catch (std::bad_alloc const&)
            {
                this->bad_alloc_thrown = true;
                skip_jobs.store(true, std::memory_order_relaxed);
                steal_all.store(true, std::memory_order_relaxed);
            }
            catch (...)
            {
                this->store_exception(std::current_exception());
                skip_jobs.store(true, std::memory_order_relaxed);
                steal_all.store(true, std::memory_order_relaxed);
            }
        }

        // Leave the current entry of a worker: release the jobs it took, and
        // wake the owners of the successors that it released. Returns the
        // number of jobs.
        std::uint32_t leave(typename layout_type::position& p,
            std::uint32_t const worker_thread) noexcept
        {
            return layout.leave(p,
                [&](std::uint32_t const owner) { wake(owner, worker_thread); });
        }

        // Spawn a task for a worker thread that doesn't run. After an
        // exception the running workers take every ready entry instead.
        void wake(std::uint32_t const worker_thread,
            std::uint32_t const self) noexcept
        {
            if (worker_thread == self ||
                skip_jobs.load(std::memory_order_relaxed))
            {
                return;
            }

            auto& active = layout.active(worker_thread);
            bool expected = false;
            if (active.load(std::memory_order_seq_cst) ||
                !active.compare_exchange_strong(
                    expected, true, std::memory_order_seq_cst))
            {
                return;
            }

            try
            {
                // the task holds a reference of its own
                task_type task{hpx::intrusive_ptr<index_queue_jobs_state>(this),
                    worker_thread, reverse_placement, allow_stealing};

                this->do_work_task(this->prepare_launch_policy(false), desc,
                    pool, HPX_MOVE(task), false);
            }
            catch (...)
            {
                // no task: the running workers take its entries
                steal_all.store(true, std::memory_order_relaxed);
                active.store(false, std::memory_order_seq_cst);
            }
        }

        // A worker found no ready entry. It stops being active, unless one of
        // its entries became ready meanwhile: a worker that released it may
        // have seen this one as active and not woken it. The store of active
        // and the loads of the counters are seq_cst, as the count down of the
        // counters and the load of active in release and wake (see
        // dependent_jobs_layout::ready), so that one of the two sides sees the
        // other. Returns whether the worker goes on.
        bool stay_active(std::uint32_t const worker_thread) noexcept
        {
            auto& active = layout.active(worker_thread);

            // no entry of a graph of one level becomes ready later, and no
            // worker is woken for one
            if (layout.single_level())
            {
                active.store(false, std::memory_order_relaxed);
                return false;
            }

            active.store(false, std::memory_order_seq_cst);

            if (!layout.find_entry(
                    worker_thread, steal_all.load(std::memory_order_relaxed)))
            {
                return false;
            }

            // a worker that saw this one inactive has spawned a task for it
            bool expected = false;
            return active.compare_exchange_strong(
                expected, true, std::memory_order_seq_cst);
        }

        // A worker thread's task has returned (or never ran).
        void deactivate(std::uint32_t const worker_thread) noexcept
        {
            layout.active(worker_thread)
                .store(false, std::memory_order_seq_cst);
        }

    public:
        template <typename Jobs_, typename F_, typename... Ts_>
        index_queue_jobs_state(std::size_t const first_thread_,
            std::size_t const num_threads_,
            std::size_t const available_threads_, Launch l, Jobs_&& jobs_,
            F_&& f_, hpx::threads::mask_cref_type mask, Ts_&&... ts_)
          : base_type(first_thread_, num_threads_, available_threads_,
                HPX_MOVE(l), mask)
          , f(HPX_FORWARD(F_, f_))
          , ts(HPX_FORWARD(Ts_, ts_)...)
          , jobs(HPX_FORWARD(Jobs_, jobs_))
          , layout(jobs.graph)
        {
        }

        void execute(hpx::threads::thread_description const& desc_,
            threads::thread_pool_base* pool_)
        {
            HPX_TRACING_MARK_EVENT("index_queue_jobs_state::execute");

            desc = desc_;
            pool = pool_;

            std::uint32_t const num_pus = this->num_threads;
            std::uint32_t const num_jobs = jobs.count_jobs(num_pus);
            HPX_ASSERT(num_jobs != 0);

            // This thread holds one more job until it can no longer store an
            // exception, so that the operation can't complete before.
            this->work_remaining.data_.store(
                std::uint64_t(num_jobs) + 1, std::memory_order_relaxed);

            // launch no more workers than there are jobs
            this->limit_threads(num_jobs);
            std::uint32_t const num_threads = this->num_threads;

            using placement = hpx::threads::thread_placement_hint;
            hpx::threads::thread_schedule_hint const hint =
                hpx::execution::experimental::get_hint(this->policy);
            reverse_placement =
                hint.placement_mode() == placement::depth_first_reverse ||
                hint.placement_mode() == placement::breadth_first_reverse;
            allow_stealing =
                !hpx::threads::do_not_share_function(hint.sharing_mode());

            // the default for this executor is depth-first placement
            jobs.make_graph(num_jobs, num_threads,
                hint.placement_mode() == placement::breadth_first ||
                    hint.placement_mode() == placement::breadth_first_reverse);
            layout.lay_out(num_threads);

            for (std::uint32_t worker_thread = 0; worker_thread != num_threads;
                ++worker_thread)
            {
                layout.active(worker_thread)
                    .store(has_work(worker_thread), std::memory_order_relaxed);
            }

            this->spawn(desc, pool, num_pus);
        }

        HPX_NO_UNIQUE_ADDRESS std::decay_t<F> f;
        HPX_NO_UNIQUE_ADDRESS hpx::tuple<std::decay_t<Ts>...> ts;
        Jobs jobs;

        // the jobs laid out over the worker threads
        layout_type layout;

        // the running workers take the entries of every worker (after an
        // exception, or when a task couldn't be spawned)
        std::atomic<bool> steal_all{false};

    private:
        std::atomic<bool> skip_jobs{false};

        // for spawning tasks
        hpx::threads::thread_description desc;
        threads::thread_pool_base* pool = nullptr;
        bool reverse_placement = false;
        bool allow_stealing = true;
    };

    ///////////////////////////////////////////////////////////////////////////
    // Create the state of an operation and start it. The state is the shared
    // state of the returned future: no future is created for each task, and
    // no further allocation is needed for the result.
    template <bool Sync, typename Jobs, typename Launch, typename F,
        typename... Ts>
    auto index_queue_start_jobs(hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t const first_thread,
        std::size_t const num_threads, Launch policy, Jobs&& jobs, F&& f,
        hpx::threads::mask_cref_type mask, Ts&&... ts)
    {
        HPX_ASSERT(pool);

        std::size_t const available_threads =
            pool->get_active_os_thread_count();
        using shared_state =
            index_queue_jobs_state<Sync, Launch, std::decay_t<Jobs>, F, Ts...>;
        hpx::intrusive_ptr<shared_state> p(
            new shared_state(first_thread, num_threads, available_threads,
                HPX_MOVE(policy), HPX_FORWARD(Jobs, jobs), HPX_FORWARD(F, f),
                mask, HPX_FORWARD(Ts, ts)...),
            false);

        p->execute(desc, pool);
        return p;
    }

    ///////////////////////////////////////////////////////////////////////////
    // An operation that runs on one worker thread runs on the calling thread
    // (see index_queue_spawning_base::spawn), so a synchronous one doesn't
    // need a shared state: it runs in a loop. An exception stops the loop and
    // is reported as the shared state reports it, bad_alloc as is, any other
    // in an exception_list.
    [[noreturn]] inline void index_queue_rethrow_inline()
    {
        try
        {
            throw;
        }
        catch (std::bad_alloc const&)
        {
            throw;
        }
        catch (...)
        {
            hpx::exception_list exceptions;
            exceptions.add(std::current_exception());
            std::rethrow_exception(hpx::detail::construct_lightweight_exception(
                HPX_MOVE(exceptions)));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename Launch, typename F, typename S, typename... Ts>
    auto index_queue_bulk_sync_execute(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, Launch policy, F&& f, S const& shape,
        hpx::threads::mask_cref_type mask, Ts&&... ts)
    {
        using result_type = detail::bulk_function_result_t<F, S, Ts...>;
        using jobs_type = chunked_shape_jobs<result_type, S>;

        // Don't spawn tasks if there is no work to be done
        if (hpx::util::begin(shape) == hpx::util::end(shape))
        {
            if constexpr (std::is_void_v<result_type>)
            {
                return;
            }
            else
            {
                return std::vector<result_type>();
            }
        }

        // One worker thread, or one element (a single chunk): run the
        // elements on the calling thread, with copies of the function and
        // the arguments, as a task gets them.
        if (num_threads == 1 || hpx::util::size(shape) == 1)
        {
            using index_pack_type = hpx::util::make_index_pack_t<sizeof...(Ts)>;
            try
            {
                std::decay_t<F> func(HPX_FORWARD(F, f));
                hpx::tuple<std::decay_t<Ts>...> args(HPX_FORWARD(Ts, ts)...);
                if constexpr (std::is_void_v<result_type>)
                {
                    for (auto it = hpx::util::begin(shape);
                        it != hpx::util::end(shape); ++it)
                    {
                        hpx::execution::experimental::detail::
                            bulk_invoke_helper(
                                index_pack_type{}, func, *it, args);
                    }
                    return;
                }
                else
                {
                    std::vector<result_type> results;
                    results.reserve(hpx::util::size(shape));
                    for (auto it = hpx::util::begin(shape);
                        it != hpx::util::end(shape); ++it)
                    {
                        results.push_back(hpx::execution::experimental::detail::
                                bulk_invoke_helper(
                                    index_pack_type{}, func, *it, args));
                    }
                    return results;
                }
            }
            catch (...)
            {
                index_queue_rethrow_inline();
            }
        }

        auto p = index_queue_start_jobs<true>(desc, pool, first_thread,
            num_threads, HPX_MOVE(policy), jobs_type(shape), HPX_FORWARD(F, f),
            mask, HPX_FORWARD(Ts, ts)...);

        // waits and rethrows, if needed
        if constexpr (std::is_void_v<result_type>)
        {
            p->get_result_void();
        }
        else
        {
            return HPX_MOVE(*p->get_result());
        }
    }

    template <typename Launch, typename F, typename S, typename... Ts>
    auto index_queue_bulk_async_execute(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, Launch policy, F&& f, S const& shape,
        hpx::threads::mask_cref_type mask, Ts&&... ts)
    {
        using result_type = detail::bulk_function_result_t<F, S, Ts...>;
        using jobs_type = chunked_shape_jobs<result_type, S>;
        using future_type = std::conditional_t<std::is_void_v<result_type>,
            hpx::future<void>, hpx::future<std::vector<result_type>>>;

        // Don't spawn tasks if there is no work to be done
        if (hpx::util::begin(shape) == hpx::util::end(shape))
        {
            if constexpr (std::is_void_v<result_type>)
            {
                return hpx::make_ready_future();
            }
            else
            {
                return hpx::make_ready_future(std::vector<result_type>());
            }
        }

        auto p = index_queue_start_jobs<false>(desc, pool, first_thread,
            num_threads, HPX_MOVE(policy), jobs_type(shape), HPX_FORWARD(F, f),
            mask, HPX_FORWARD(Ts, ts)...);

        return hpx::traits::future_access<future_type>::create(HPX_MOVE(p));
    }

    template <typename Launch, typename F, typename Graph, typename... Ts>
    void index_queue_bulk_sync_execute_dependent(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, Launch policy, F&& f, Graph const& graph,
        hpx::threads::mask_cref_type mask, Ts&&... ts)
    {
        HPX_ASSERT(graph.finished());

        // Don't spawn tasks if there is no work to be done
        if (graph.jobs() == 0)
        {
            return;
        }

        // One worker thread, or one job: run the jobs level by level on the
        // calling thread.
        if (num_threads == 1 || graph.jobs() == 1)
        {
            using index_pack_type = hpx::util::make_index_pack_t<sizeof...(Ts)>;
            auto args = hpx::forward_as_tuple(ts...);
            try
            {
                if (graph.jobs() == 1)
                {
                    hpx::execution::experimental::detail::bulk_invoke_helper(
                        index_pack_type{}, f,
                        static_cast<std::uint32_t>(graph.first_job(0)), args);
                    return;
                }

                hpx::execution::experimental::level_order<Graph> const order(
                    graph);
                for (std::uint32_t level = 0; level != order.levels(); ++level)
                {
                    for (std::uint32_t const job : order.jobs_of_level(level))
                    {
                        hpx::execution::experimental::detail::
                            bulk_invoke_helper(index_pack_type{}, f, job, args);
                    }
                }
                return;
            }
            catch (...)
            {
                index_queue_rethrow_inline();
            }
        }

        auto p = index_queue_start_jobs<true>(desc, pool, first_thread,
            num_threads, HPX_MOVE(policy), graph_jobs<Graph>(graph),
            HPX_FORWARD(F, f), mask, HPX_FORWARD(Ts, ts)...);

        // waits and rethrows, if needed
        p->get_result_void();
    }

    template <typename Launch, typename F, typename Graph, typename... Ts>
    hpx::future<void> index_queue_bulk_async_execute_dependent(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, Launch policy, F&& f, Graph const& graph,
        hpx::threads::mask_cref_type mask, Ts&&... ts)
    {
        HPX_ASSERT(graph.finished());

        // Don't spawn tasks if there is no work to be done
        if (graph.jobs() == 0)
        {
            return hpx::make_ready_future();
        }

        auto p = index_queue_start_jobs<false>(desc, pool, first_thread,
            num_threads, HPX_MOVE(policy), graph_jobs<Graph>(graph),
            HPX_FORWARD(F, f), mask, HPX_FORWARD(Ts, ts)...);

        return hpx::traits::future_access<hpx::future<void>>::create(
            HPX_MOVE(p));
    }
}    // namespace hpx::parallel::execution::detail

// A worker's task runs its share of the jobs, each one or more calls of the
// bulk function, so its size is derived from the size of that function.
template <typename SharedState, hpx::threads::task_size Size>
struct hpx::traits::get_task_size<
    hpx::parallel::execution::detail::index_queue_jobs_task<SharedState>, Size>
{
    static constexpr threads::task_size value = Size;

    [[nodiscard]] static constexpr threads::task_size call(
        hpx::parallel::execution::detail::index_queue_jobs_task<
            SharedState> const& f) noexcept
    {
        using function_type = std::decay_t<decltype(f.state->f)>;

        threads::task_size const size = threads::bulk_task_size(
            get_task_size<function_type>::call(f.state->f),
            f.state->jobs.calls_per_worker(f.state->num_threads));
        return size == threads::task_size::unknown ? Size : size;
    }
};

#include <hpx/config/warnings_suffix.hpp>
