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
#include <hpx/executors/detail/bulk_invoke_helper.hpp>
#include <hpx/modules/async_base.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/iterator_support.hpp>

#include <hpx/modules/memory.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/modules/type_support.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <exception>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parallel::execution::detail {

    ///////////////////////////////////////////////////////////////////////////
    // This struct encapsulates the work done by one worker thread.
    template <typename SharedState>
    struct task_function_result
    {
        // not const, so that the task is moved, not copied, when it is
        // handed to the new thread
        hpx::intrusive_ptr<SharedState> state;
        std::size_t const size;
        std::uint32_t const chunk_size;
        std::uint32_t const worker_thread;
        bool const reverse_placement;
        bool const allow_stealing;

        // Take a chunk from the local queue, or else from the opposite end of
        // one of the neighboring queues.
        template <hpx::concurrency::detail::queue_end Which>
        hpx::optional<std::uint32_t> take_chunk() const
        {
            if (auto index =
                    state->queues[worker_thread].data_.template pop<Which>())
            {
                return index;
            }

            if (allow_stealing)
            {
                constexpr auto opposite_end =
                    hpx::concurrency::detail::opposite_end_v<Which>;

                auto const num_threads = state->num_threads;
                for (std::uint32_t offset = 1; offset != num_threads; ++offset)
                {
                    std::size_t neighbor_thread = worker_thread + offset;
                    if (neighbor_thread >= num_threads)
                        neighbor_thread -= num_threads;

                    if (auto index = state->queues[neighbor_thread]
                            .data_.template pop<opposite_end>())
                    {
                        return index;
                    }
                }
            }
            return {};
        }

        // Perform the work in one element indexed by index. The index
        // represents a range of indices (iterators) in the given shape. Each
        // chunk taken from a queue is counted in done before it runs.
        template <hpx::concurrency::detail::queue_end Which>
        void do_work(std::uint32_t& done) const
        {
            // A worker that starts after all chunks are done has nothing to do.
            if (state->chunks_remaining.data_.load(std::memory_order_acquire) ==
                0)
            {
                return;
            }

            // Take a chunk before copying the function and its arguments: the
            // operation can't complete before the chunk is counted in finish,
            // so the copies are made and destroyed while it is still running.
            // A worker that finds no chunk doesn't touch them.
            auto const first = take_chunk<Which>();
            if (!first)
            {
                return;
            }
            ++done;

            // explicitly copy function (object) and arguments
            auto f = state->f;
            auto ts = state->ts;
            auto& results = state->results;

            using index_pack_type =
                hpx::detail::fused_index_pack_t<decltype(ts)>;

            auto const run_chunk = [&](std::uint32_t const index) {
                auto const i_begin = index * chunk_size;
                auto const i_end = (std::min) (i_begin + chunk_size,
                    static_cast<std::uint32_t>(size));

                auto it = std::next(hpx::util::begin(state->shape), i_begin);
                for (std::uint32_t i = i_begin; i != i_end; (void) ++it, ++i)
                {
                    results[i] = hpx::execution::experimental::detail::
                        bulk_invoke_helper(index_pack_type{}, f, *it, ts);
                }
            };

            HPX_TRACING_MARK_EVENT("do_work_chunk");
            run_chunk(*first);

            hpx::optional<std::uint32_t> index;

            // Handle local queue first
            auto& local_queue = state->queues[worker_thread].data_;
            while ((index = local_queue.template pop<Which>()))
            {
                HPX_TRACING_MARK_EVENT("do_work_chunk");
                ++done;
                run_chunk(*index);
            }

            if (allow_stealing)
            {
                // Then steal from the opposite end of the neighboring queues
                constexpr auto opposite_end =
                    hpx::concurrency::detail::opposite_end_v<Which>;

                auto const num_threads = state->num_threads;
                for (std::uint32_t offset = 1; offset != num_threads; ++offset)
                {
                    std::size_t neighbor_thread = worker_thread + offset;
                    if (neighbor_thread >= num_threads)
                        neighbor_thread -= num_threads;

                    auto& neighbor_queue = state->queues[neighbor_thread].data_;
                    while (
                        (index = neighbor_queue.template pop<opposite_end>()))
                    {
                        HPX_TRACING_MARK_EVENT("do_work_chunk (stealing)");
                        ++done;
                        run_chunk(*index);
                    }
                }
            }
        }

        // Store an exception and mark that an exception was thrown in the
        // operation state. This function assumes that there is a current
        // exception. Storing allocates: if that fails, the operation reports
        // bad_alloc instead.
        template <typename Exception>
        void store_exception(Exception e) const noexcept
        {
            try
            {
                // NOLINTNEXTLINE(bugprone-throw-keyword-missing)
                state->exceptions.add(HPX_MOVE(e));
            }
            catch (...)
            {
                state->bad_alloc_thrown = true;
            }
        }

        // After an exception, the chunks left in the worker's own queue are
        // not run, only counted in done. The other workers go on with their
        // chunks and may store exceptions of their own.
        template <hpx::concurrency::detail::queue_end Which>
        void skip_work(std::uint32_t& done) const noexcept
        {
            auto& local_queue = state->queues[worker_thread].data_;
            while (local_queue.template pop<Which>())
            {
                ++done;
            }
        }

        // Finish the work for one worker thread, which has taken done chunks.
        void finish(std::uint32_t const done) const noexcept
        {
            HPX_TRACING_MARK_EVENT("finish");

            state->finish_chunks(done);

            // tell the scheduler that this task has finished running
            auto const* thread_data =
                hpx::threads::get_thread_id_data(hpx::threads::get_self_id());
            if (thread_data != nullptr)
            {
                thread_data->get_scheduler_base()->do_some_work(
                    static_cast<std::size_t>(-1));
            }
        }

        // Entry point for the worker thread. It will attempt to do its local
        // work, catch any exceptions, and then call set_value or set_exception
        // on the shared state.
        void operator()() const noexcept
        {
            using hpx::concurrency::detail::queue_end;

            std::uint32_t done = 0;
            try
            {
                // Execute task function
                if (reverse_placement)
                {
                    // schedule chunks from the end, if needed
                    do_work<queue_end::right>(done);
                }
                else
                {
                    do_work<queue_end::left>(done);
                }
            }
            catch (std::bad_alloc const&)
            {
                state->bad_alloc_thrown = true;
                skip_own_work(done);
            }
            catch (...)
            {
                store_exception(std::current_exception());
                skip_own_work(done);
            }

            finish(done);
        }

    private:
        void skip_own_work(std::uint32_t& done) const noexcept
        {
            using hpx::concurrency::detail::queue_end;
            if (reverse_placement)
            {
                skip_work<queue_end::right>(done);
            }
            else
            {
                skip_work<queue_end::left>(done);
            }
        }
    };

    ////////////////////////////////////////////////////////////////////////////
    // Extend the shared state of the returned future allowing to keep alive all
    // data needed for the scheduling
    template <bool Sync, typename Result, typename Launch, typename F,
        typename Shape, typename... Ts>
    struct index_queue_bulk_state_result final
      : lcos::detail::future_data_base<std::vector<Result>>
    {
    private:
        using base_type = lcos::detail::future_data_base<std::vector<Result>>;
        using init_no_addref = base_type::init_no_addref;

        // Compute a chunk size given a number of worker threads and a total
        // number of items n.
        constexpr std::uint32_t get_chunk_size(
            std::uint32_t const n) const noexcept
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

        HPX_FORCEINLINE constexpr std::uint32_t wrapped_pu_num(
            std::uint32_t pu, bool const needs_wraparound) const noexcept
        {
            if (!needs_wraparound || pu < pool_threads)
            {
                return pu;
            }

            while (pu >= pool_threads)
            {
                pu -= pool_threads;
            }
            return pu;
        }

        hpx::threads::mask_type limit_mask(
            hpx::threads::mask_cref_type orgmask,
            std::uint32_t const num_threads_to_keep,
            std::uint32_t const num_pus) const
        {
            std::uint32_t const num_cores =    //-V101
                hpx::threads::hardware_concurrency();
            auto const& rp = hpx::resource::get_partitioner();
            bool const needs_wraparound =
                num_pus > pool_threads || first_thread != 0;

            auto mask = hpx::threads::mask_type();
            hpx::threads::resize(mask, num_cores);
            for (std::uint32_t i = 0, pu = 0;
                i != num_threads_to_keep && pu != num_pus; ++pu)
            {
                std::size_t const pu_num = rp.get_pu_num(
                    wrapped_pu_num(pu + first_thread, needs_wraparound));
                if (hpx::threads::test(orgmask, pu_num) &&
                    !hpx::threads::test(mask, pu_num))
                {
                    hpx::threads::set(mask, pu_num);
                    ++i;
                }
            }
            return mask;
        }

        // Initialize a queue for a worker thread.
        void init_queue_depth_first(
            std::size_t const worker_thread, std::size_t const size) noexcept
        {
            auto& queue = queues[worker_thread].data_;
            auto const part_begin = (worker_thread * size) / num_threads;
            auto const part_end = (worker_thread * size + size) / num_threads;

            HPX_ASSERT_MSG(
                size <= static_cast<std::size_t>(
                            (std::numeric_limits<std::uint32_t>::max)()),
                "init_queue_depth_first: ranges larger than "
                "UINT32_MAX are not supported");

            queue.reset(static_cast<std::uint32_t>(part_begin),
                static_cast<std::uint32_t>(part_end));
        }

        void init_queue_breadth_first(
            std::size_t const worker_thread, std::size_t const size) noexcept
        {
            auto& queue = queues[worker_thread].data_;
            auto const num_steps = size / num_threads + 1;
            auto const part_begin = worker_thread;
            auto part_end = (std::min) (size + num_threads - 1,
                part_begin + num_steps * num_threads);
            auto const remainder = (part_end - part_begin) % num_threads;
            if (remainder != 0)
            {
                part_end -= remainder;
            }

            HPX_ASSERT_MSG(
                size <= static_cast<std::size_t>(
                            (std::numeric_limits<std::uint32_t>::max)()),
                "init_queue_breadth_first: ranges larger than "
                "UINT32_MAX are not supported");

            queue.reset(static_cast<std::uint32_t>(part_begin),
                static_cast<std::uint32_t>(part_end),
                static_cast<std::uint32_t>(num_threads));
        }

        // Prepare policy to be used for spawning new HPX threads
        auto prepare_launch_policy(bool const dont_bind_to_core)
        {
            auto post_policy = policy;

            // run task on small stack (except if stackless threads should be
            // used)
            auto current_stacksize =
                hpx::execution::experimental::get_stacksize(policy);
            if (current_stacksize != threads::thread_stacksize::nostack)
            {
                post_policy = hpx::execution::experimental::with_stacksize(
                    policy, threads::thread_stacksize::small_);
            }

            if (dont_bind_to_core)
            {
                // Make sure the new task is not bound to a particular core, if
                // requested. This prevents the main thread from potentially
                // being occupied in asynchronous scenarios.
                hpx::threads::thread_priority const priority =
                    hpx::execution::experimental::get_priority(post_policy);
                if (priority == hpx::threads::thread_priority::bound)
                {
                    post_policy =
                        hpx::execution::experimental::with_priority(post_policy,
                            hpx::threads::thread_priority::initially_bound);
                }
            }

            return post_policy;
        }

        // Spawn a task which will process a number of chunks. If the queue
        // contains no chunks no task will be spawned.
        template <typename Policy, typename Task>
        void do_work_task(Policy&& post_policy,
            hpx::threads::thread_description const& desc,
            threads::thread_pool_base* pool, bool const needs_wraparound,
            Task&& task_f) const
        {
            std::uint32_t const worker_thread = task_f.worker_thread;
            if (queues[worker_thread].data_.empty())
            {
                // If the queue is empty we don't spawn a task: it has no chunks
                // to count.
                return;
            }

            // launch task on new HPX-thread
            auto hint = hpx::execution::experimental::get_hint(policy);
            if (hint.mode() == hpx::threads::thread_schedule_hint_mode::none &&
                hint.hint == -1)
            {
                // apply hint if none was given
                hint.mode(hpx::threads::thread_schedule_hint_mode::thread);
                hint.hint = static_cast<std::int16_t>(
                    wrapped_pu_num(worker_thread + first_thread,
                        needs_wraparound));

                hpx::detail::post_policy_dispatch<Launch>::call(
                    hpx::execution::experimental::with_hint(
                        HPX_FORWARD(Policy, post_policy), hint),
                    desc, pool, HPX_FORWARD(Task, task_f));
            }
            else
            {
                hpx::detail::post_policy_dispatch<Launch>::call(
                    HPX_FORWARD(Policy, post_policy), desc, pool,
                    HPX_FORWARD(Task, task_f));
            }
        }

    public:
        template <typename F_, typename... Ts_>
        index_queue_bulk_state_result(std::size_t const first_thread_,
            std::size_t const num_threads_,
            std::size_t const available_threads_, Launch l, F_&& f,
            Shape const& shape, hpx::threads::mask_cref_type mask,
            Ts_&&... ts) noexcept
          : base_type(init_no_addref{})
          , first_thread(static_cast<std::uint32_t>(first_thread_))
          , num_threads(static_cast<std::uint32_t>(num_threads_))
          , pool_threads(static_cast<std::uint32_t>(available_threads_))
          , available_threads(
                (std::min) (static_cast<std::uint32_t>(available_threads_),
                    num_threads))
          , policy(HPX_MOVE(l))
          , f(HPX_FORWARD(F_, f))
          , shape(shape)
          , ts(HPX_FORWARD(Ts_, ts)...)
          , pu_mask(mask)
          , queues(num_threads)
        {
            HPX_ASSERT(hpx::threads::count(pu_mask) == available_threads);
        }

        // Count done chunks as finished. The operation completes once all of
        // its chunks are done, so it doesn't wait for a worker thread that
        // started only after the other workers took all of its chunks: that
        // thread finds nothing to do. The caller that finishes the last chunks
        // calls set_exception if there is an exception, otherwise set_value.
        void finish_chunks(std::uint32_t const done) noexcept
        {
            if (done == 0 ||
                chunks_remaining.data_.fetch_sub(
                    done, std::memory_order_acq_rel) != done)
            {
                return;
            }

            if (bad_alloc_thrown.load(std::memory_order_relaxed))
            {
                try
                {
                    throw std::bad_alloc();
                }
                catch (...)
                {
                    this->set_exception(std::current_exception());
                }
            }
            else if (exceptions.size() != 0)
            {
                this->set_exception(
                    hpx::detail::construct_lightweight_exception(
                        HPX_MOVE(exceptions)));
            }
            else
            {
                this->set_data(HPX_MOVE(results));
            }
        }

    private:
        // Store the current exception, which was thrown while spawning a task.
        void store_current_exception() noexcept
        {
            try
            {
                throw;
            }
            catch (std::bad_alloc const&)
            {
                bad_alloc_thrown = true;
            }
            catch (...)
            {
                try
                {
                    exceptions.add(std::current_exception());
                }
                catch (...)
                {
                    bad_alloc_thrown = true;
                }
            }
        }

        // Take the chunks of the queues of the given worker threads, which
        // have no task, and count them as done.
        void skip_queues(
            std::uint32_t worker_thread, std::uint32_t const end) noexcept
        {
            using hpx::concurrency::detail::queue_end;

            std::uint32_t skipped = 0;
            for (; worker_thread != end; ++worker_thread)
            {
                auto& queue = queues[worker_thread].data_;
                while (queue.template pop<queue_end::left>())
                {
                    ++skipped;
                }
            }
            finish_chunks(skipped);
        }

    public:
        void execute(hpx::threads::thread_description const& desc,
            threads::thread_pool_base* pool)
        {
            HPX_TRACING_MARK_EVENT("index_queue_spawning::execute");

            auto const size =
                static_cast<std::uint32_t>(hpx::util::size(shape));

            // Calculate chunk size and number of chunks
            std::uint32_t chunk_size = get_chunk_size(size);
            std::uint32_t const num_chunks =
                (size + chunk_size - 1) / chunk_size;
            // This thread holds one more chunk until it can no longer store an
            // exception, so that the operation can't complete before.
            chunks_remaining.data_.store(
                num_chunks + 1, std::memory_order_relaxed);

            // launch only as many tasks as we have chunks
            std::uint32_t const num_pus = num_threads;
            if (num_chunks < static_cast<std::uint32_t>(num_threads))
            {
                num_threads = num_chunks;
                pu_mask = limit_mask(pu_mask, num_chunks, num_pus);

                available_threads = (std::min) (available_threads, num_threads);
            }

            HPX_ASSERT(hpx::threads::count(pu_mask) == available_threads);

            // thread placement
            hpx::threads::thread_schedule_hint const hint =
                hpx::execution::experimental::get_hint(policy);

            using placement = hpx::threads::thread_placement_hint;

            // Initialize the queues for all worker threads so that worker
            // threads can start stealing immediately when they start.

            bool const breadth_first_placement =
                hint.placement_mode() == placement::breadth_first ||
                hint.placement_mode() == placement::breadth_first_reverse;
            for (std::uint32_t worker_thread = 0; worker_thread != num_threads;
                ++worker_thread)
            {
                if (breadth_first_placement)
                {
                    init_queue_breadth_first(worker_thread, num_chunks);
                }
                else
                {
                    // the default for this executor is depth-first placement
                    init_queue_depth_first(worker_thread, num_chunks);
                }
            }

            // make room for generated results
            results.resize(size);

            // Spawn the worker threads for all except the local queue.
            auto local_worker_thread =
                static_cast<std::uint32_t>(hpx::get_local_worker_thread_num());
            std::uint32_t worker_thread = 0;
            bool main_thread_ok = false;

            bool const needs_wraparound =
                num_pus > pool_threads || first_thread != 0;

            auto const& rp = hpx::resource::get_partitioner();
            std::size_t main_pu_num;
            if (local_worker_thread != static_cast<std::uint32_t>(-1))
            {
                main_pu_num = rp.get_pu_num(
                    wrapped_pu_num(local_worker_thread, needs_wraparound));
            }
            else
            {
                main_pu_num = hpx::threads::find_first(pu_mask);
            }

            if (num_threads == 1 || !hpx::threads::test(pu_mask, main_pu_num))
            {
                main_thread_ok = true;
                local_worker_thread = worker_thread++;
                main_pu_num = rp.get_pu_num(
                    wrapped_pu_num(local_worker_thread + first_thread,
                        needs_wraparound));
            }

            // prepare launch policy for all new HPX threads once
            auto post_policy = prepare_launch_policy(false);

            bool const reverse_placement =
                hint.placement_mode() == placement::depth_first_reverse ||
                hint.placement_mode() == placement::breadth_first_reverse;
            bool const allow_stealing =
                !hpx::threads::do_not_share_function(hint.sharing_mode());

            // Each worker thread gets a task, which adopts one of the
            // references set here. The caller holds the only other reference.
            // A task that isn't spawned because its queue is empty releases
            // its reference when it is destroyed.
            HPX_ASSERT(this->count_ == 1);
            this->count_.store(
                static_cast<long>(num_threads) + 1, std::memory_order_release);
            std::uint32_t adopted = 0;

            try
            {
                for (std::uint32_t pu = 0;
                    worker_thread != num_threads && pu != num_pus; ++pu)
                {
                    std::uint32_t const thread_num =
                        wrapped_pu_num(pu + first_thread, needs_wraparound);
                    std::size_t const pu_num = rp.get_pu_num(thread_num);

                    // The queue for the local thread is handled later inline.
                    if (!main_thread_ok && thread_num == local_worker_thread &&
                        allow_stealing)
                    {
                        // The initializing thread is expected to participate
                        // in evaluating parallel regions, but only if
                        // stealing is allowed.
                        HPX_ASSERT(hpx::threads::test(pu_mask, pu_num));
                        main_thread_ok = true;
                        local_worker_thread = worker_thread++;
                        main_pu_num = pu_num;
                        continue;
                    }

                    // don't double-book the core that runs the main thread
                    if (main_thread_ok && main_pu_num == pu_num)
                    {
                        continue;
                    }

                    // create an HPX thread only for cores in the given PU-mask
                    if (!hpx::threads::test(pu_mask, pu_num))
                    {
                        continue;
                    }

                    // Schedule task for this worker thread
                    ++adopted;
                    do_work_task(post_policy, desc, pool, needs_wraparound,
                        task_function_result<index_queue_bulk_state_result>{
                            hpx::intrusive_ptr<index_queue_bulk_state_result>(
                                this, false),
                            size, chunk_size, worker_thread, reverse_placement,
                            allow_stealing});

                    ++worker_thread;
                }

                // there have to be as many HPX threads as there are set bits
                // in the PU-mask
                HPX_ASSERT(worker_thread == num_threads);
            }
            catch (...)
            {
                // The tasks already spawned run, and the caller waits for
                // them. The chunks of the queues without a task are counted as
                // done, so that the operation completes. The local queue, if
                // it has been assigned, is not one of them.
                store_current_exception();
                skip_queues(worker_thread, num_threads);
            }

            // Release the references of the tasks that were not created.
            if (main_thread_ok)
            {
                ++adopted;
            }
            if (adopted != num_threads)
            {
                this->count_ -= static_cast<long>(num_threads - adopted);
            }

            // the main thread should have been associated with a queue
            if (main_thread_ok)
            {
                // Handle the queue for the local thread.
                task_function_result<index_queue_bulk_state_result> local_task{
                    hpx::intrusive_ptr<index_queue_bulk_state_result>(
                        this, false),
                    size, chunk_size, local_worker_thread, reverse_placement,
                    allow_stealing};

                if constexpr (Sync)
                {
                    // execute directly, if non-async. If the queue is empty we
                    // don't execute the task: it has no chunks to count.
                    if (!queues[local_worker_thread].data_.empty())
                    {
                        local_task();
                    }
                }
                else
                {
                    try
                    {
                        do_work_task(prepare_launch_policy(true), desc, pool,
                            needs_wraparound, HPX_MOVE(local_task));
                    }
                    catch (...)
                    {
                        store_current_exception();
                        skip_queues(
                            local_worker_thread, local_worker_thread + 1);
                    }
                }
            }

            // release the chunk this thread holds
            finish_chunks(1);
        }

        std::uint32_t first_thread;
        std::uint32_t num_threads;
        std::uint32_t pool_threads;
        std::uint32_t available_threads;
        Launch policy;
        HPX_NO_UNIQUE_ADDRESS std::decay_t<F> f;
        Shape shape;
        HPX_NO_UNIQUE_ADDRESS hpx::tuple<std::decay_t<Ts>...> ts;
        std::vector<Result> results;

        hpx::threads::mask_type pu_mask;
        std::vector<hpx::util::cache_aligned_data<
            hpx::concurrency::detail::non_contiguous_index_queue<>>>
            queues;
        hpx::util::cache_aligned_data<std::atomic<std::uint32_t>>
            chunks_remaining;

        std::atomic<bool> bad_alloc_thrown{false};
        hpx::exception_list exceptions;
    };

    ///////////////////////////////////////////////////////////////////////////
    // This specialization avoids creating a future for each of the scheduled
    // tasks. It also avoids an additional allocation by directly returning a
    // hpx::future.
    template <typename Launch, typename F, typename S, typename... Ts>
    auto index_queue_bulk_sync_execute_result(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, Launch policy, F&& f, S const& shape,
        hpx::threads::mask_cref_type mask, Ts&&... ts)
    {
        HPX_ASSERT(pool);

        using result_type = detail::bulk_function_result_t<F, S, Ts...>;

        // Don't spawn tasks if there is no work to be done
        if (hpx::util::begin(shape) != hpx::util::end(shape))
        {
            std::size_t available_threads = pool->get_active_os_thread_count();
            using shared_state = index_queue_bulk_state_result<true,
                result_type, Launch, F, S, Ts...>;
            hpx::intrusive_ptr<shared_state> p(
                new shared_state(first_thread, num_threads, available_threads,
                    HPX_MOVE(policy), HPX_FORWARD(F, f), shape, mask,
                    HPX_FORWARD(Ts, ts)...),
                false);

            p->execute(desc, pool);
            return *p->get_result();    // waits and rethrows, if needed
        }

        return std::vector<result_type>();
    }

    ////////////////////////////////////////////////////////////////////////////
    template <typename Launch, typename F, typename S, typename... Ts>
    decltype(auto) index_queue_bulk_async_execute_result(
        hpx::threads::thread_description const& desc,
        threads::thread_pool_base* pool, std::size_t first_thread,
        std::size_t num_threads, Launch policy, F&& f, S const& shape,
        hpx::threads::mask_cref_type mask, Ts&&... ts)
    {
        HPX_ASSERT(pool);

        using result_type = detail::bulk_function_result_t<F, S, Ts...>;

        // Don't spawn tasks if there is no work to be done
        if (hpx::util::begin(shape) == hpx::util::end(shape))
        {
            return hpx::make_ready_future(std::vector<result_type>());
        }

        std::size_t available_threads = pool->get_active_os_thread_count();
        using shared_state = index_queue_bulk_state_result<false, result_type,
            Launch, F, S, Ts...>;
        hpx::intrusive_ptr<shared_state> p(
            new shared_state(first_thread, num_threads, available_threads,
                HPX_MOVE(policy), HPX_FORWARD(F, f), shape, mask,
                HPX_FORWARD(Ts, ts)...),
            false);

        p->execute(desc, pool);

        return hpx::traits::future_access<
            hpx::future<std::vector<result_type>>>::create(HPX_MOVE(p));
    }
}    // namespace hpx::parallel::execution::detail

// A worker's task runs its share of the elements of the shape, each a call of
// the bulk function, so its size is derived from the size of that function.
template <typename SharedState, hpx::threads::task_size Size>
struct hpx::traits::get_task_size<
    hpx::parallel::execution::detail::task_function_result<SharedState>, Size>
{
    static constexpr threads::task_size value = Size;

    [[nodiscard]] static constexpr threads::task_size call(
        hpx::parallel::execution::detail::task_function_result<
            SharedState> const& f) noexcept
    {
        using function_type = std::decay_t<decltype(f.state->f)>;

        std::size_t const num_threads = f.state->num_threads;
        std::size_t const calls = num_threads == 0 ?
            f.size :
            (f.size + num_threads - 1) / num_threads;

        threads::task_size const size = threads::bulk_task_size(
            get_task_size<function_type>::call(f.state->f), calls);
        return size == threads::task_size::unknown ? Size : size;
    }
};

#include <hpx/config/warnings_suffix.hpp>
