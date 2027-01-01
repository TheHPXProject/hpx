//  Copyright (c) 2021 ETH Zurich
//  Copyright (c) 2022-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/executors/thread_pool_scheduler.hpp>
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/type_support.hpp>

#include <algorithm>
#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace hpx::execution::experimental::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Compute a chunk size given a number of worker threads and a total number
    // of items. Returns a power-of-2 chunk size that results in at least 8
    // chunks per worker thread and at least 4 chunks per worker thread.
    // If items < num_threads, returns a power-of-2 chunk
    // size that results in at most 8 and
    // at least 4 chunks per worker thread.
    HPX_CXX_CORE_EXPORT constexpr std::uint32_t get_bulk_scheduler_chunk_size(
        std::uint32_t const num_threads, std::size_t const n) noexcept
    {
        std::uint64_t chunk_size = 1;
        while (chunk_size * num_threads * 8 < n)
        {
            chunk_size *= 2;
        }
        return static_cast<std::uint32_t>(chunk_size);
    }

    // For bulk_chunked: create exactly num_threads large chunks (one per worker).
    // Unlike get_bulk_scheduler_chunk_size which creates ~8x more chunks per
    // thread for fine-grained work stealing, this variant maximises spatial
    // locality and minimises work-stealing queue overhead for the chunked case.
    // Work stealing is still attempted but rarely needed for uniform workloads.
    HPX_CXX_CORE_EXPORT constexpr std::uint32_t
    get_bulk_scheduler_chunk_size_chunked(
        std::uint32_t const num_threads, std::size_t const n) noexcept
    {
        if (num_threads == 0)
            return static_cast<std::uint32_t>(n);
        auto const t = static_cast<std::size_t>(num_threads);
        return static_cast<std::uint32_t>(n / t + (n % t != 0 ? 1 : 0));
    }

    HPX_CXX_CORE_EXPORT inline std::uint32_t get_bulk_scheduler_num_chunks(
        std::uint32_t const n, std::uint32_t const chunk_size)
    {
        HPX_ASSERT(chunk_size != 0);
        auto const num_chunks = n / chunk_size + (n % chunk_size != 0 ? 1 : 0);

        // Reserve one additional count while worker tasks are dispatched.
        if (num_chunks == (std::numeric_limits<std::uint32_t>::max)())
        {
            HPX_THROW_EXCEPTION(hpx::error::length_error,
                "thread_pool_scheduler bulk",
                "bulk chunk count exceeds the completion counter capacity");
        }
        return num_chunks;
    }

    HPX_CXX_CORE_EXPORT inline std::uint32_t checked_bulk_scheduler_shape_size(
        std::uintmax_t const size)
    {
        if (size > (std::numeric_limits<std::uint32_t>::max)())
        {
            HPX_THROW_EXCEPTION(hpx::error::length_error,
                "thread_pool_scheduler bulk",
                "bulk shapes larger than UINT32_MAX are not supported");
        }
        return static_cast<std::uint32_t>(size);
    }

    /// Round a chunk up to a multiple of 16 when it is
    /// smaller than size
    HPX_CXX_CORE_EXPORT constexpr std::uint32_t align_chunk_for_vectorization(
        std::uint32_t chunk, std::uint32_t const size) noexcept
    {
        constexpr std::uint32_t g = 16;
        if (chunk == 0 || chunk >= size)
            return chunk;
        std::uint64_t c = chunk;
        if (c % g != 0)
        {
            c = ((c + g - 1) / g) * g;
        }
        if (c > size)
            c = size;
        return static_cast<std::uint32_t>(c);
    }

    // For bulk_unchunked: f(index, ...)
    HPX_CXX_CORE_EXPORT template <std::size_t... Is, typename F, typename T,
        typename Ts>
    constexpr void bulk_scheduler_invoke_helper(
        hpx::util::index_pack<Is...>, F&& f, T&& t, Ts& ts)
    {
        HPX_INVOKE(HPX_FORWARD(F, f), HPX_FORWARD(T, t), hpx::get<Is>(ts)...);
    }

    // For bulk_chunked: f(start, end, ...)
    HPX_CXX_CORE_EXPORT template <std::size_t... Is, typename F, typename Start,
        typename End, typename Ts>
    constexpr void bulk_scheduler_invoke_helper_chunked(
        hpx::util::index_pack<Is...>, F&& f, Start&& start, End&& end, Ts& ts)
    {
        HPX_INVOKE(HPX_FORWARD(F, f), HPX_FORWARD(Start, start),
            HPX_FORWARD(End, end), hpx::get<Is>(ts)...);
    }

    // The workers a bulk operation runs on: num_threads of them from
    // first_thread on, limited to the ones that exist (at least the last one).
    // The mask, the queues, and the dispatch all use this range.
    HPX_CXX_CORE_EXPORT struct bulk_worker_range
    {
        std::size_t first_thread;
        std::size_t num_threads;
    };

    HPX_CXX_CORE_EXPORT inline bulk_worker_range get_bulk_worker_range(
        std::size_t first_thread, std::size_t num_threads)
    {
        std::size_t const total_threads =
            hpx::resource::get_partitioner().get_num_threads();
        if (first_thread < total_threads)
        {
            num_threads =
                (std::min) (num_threads, total_threads - first_thread);
        }
        else
        {
            first_thread = total_threads > 0 ? (total_threads - 1) : 0;
            num_threads = (std::min) (num_threads, static_cast<std::size_t>(1));
        }
        return {first_thread, num_threads};
    }

    HPX_CXX_CORE_EXPORT inline hpx::threads::mask_type full_mask(
        std::size_t first_thread, std::size_t num_threads)
    {
        auto const& rp = hpx::resource::get_partitioner();

        std::size_t const overall_threads =
            hpx::threads::hardware_concurrency();
        auto const range = get_bulk_worker_range(first_thread, num_threads);
        first_thread = range.first_thread;
        num_threads = range.num_threads;

        auto mask = hpx::threads::mask_type();
        hpx::threads::resize(mask, overall_threads);
        for (std::size_t i = 0; i != num_threads; ++i)
        {
            auto thread_mask = rp.get_pu_mask(i + first_thread);
            for (std::size_t j = 0; j != overall_threads; ++j)
            {
                if (threads::test(thread_mask, j))
                {
                    threads::set(mask, j);
                }
            }
        }
        return mask;
    }

    HPX_CXX_CORE_EXPORT inline hpx::threads::mask_type limit_mask(
        hpx::threads::mask_cref_type orgmask, std::size_t num_threads)
    {
        std::size_t const num_cores = hpx::threads::hardware_concurrency();

        auto mask = hpx::threads::mask_type();
        hpx::threads::resize(mask, num_cores);
        for (std::size_t i = 0, j = 0; i != num_threads && j != num_cores; ++j)
        {
            if (hpx::threads::test(orgmask, j))
            {
                hpx::threads::set(mask, j);
                ++i;
            }
        }
        return mask;
    }

    HPX_CXX_CORE_EXPORT template <typename OperationState>
    struct task_function;

    HPX_CXX_CORE_EXPORT template <typename OperationState>
    struct set_value_loop_visitor
    {
        OperationState* const op_state;
        task_function<OperationState> const* const task_f;

        [[noreturn]] void operator()(hpx::monostate) const noexcept
        {
            HPX_UNREACHABLE;
        }

    private:
        // Perform the work in one element indexed by index. The index
        // represents a range of indices (iterators) in the given shape.
        template <typename Ts>
        void do_work_chunk(Ts& ts, std::uint32_t const index) const
        {
            using index_pack_type = hpx::detail::fused_index_pack_t<Ts>;

            HPX_TRACING_MARK_EVENT(
                "set_value_loop_visitor::do_work_chunk(chunking)");

            auto const i_begin =
                static_cast<std::size_t>(index) * op_state->chunk_size;
            auto const i_end = i_begin +
                (std::min) (static_cast<std::size_t>(op_state->chunk_size),
                    static_cast<std::size_t>(op_state->size) - i_begin);

            if constexpr (OperationState::is_chunked)
            {
                // bulk_chunked: f(start, end, values...)
                bulk_scheduler_invoke_helper_chunked(
                    index_pack_type{}, op_state->f, i_begin, i_end, ts);
            }
            else
            {
                // bulk_unchunked: one element call f(shape_index, values...) per i.
                auto it = std::ranges::next(
                    hpx::util::begin(op_state->shape), i_begin);
                for (auto i = i_begin; i < i_end; ++i, ++it)
                {
                    bulk_scheduler_invoke_helper(
                        index_pack_type{}, op_state->f, *it, ts);
                }
            }
        }

        template <hpx::concurrency::detail::queue_end Which, typename Ts>
        void do_work(Ts& ts) const
        {
            auto worker_thread = task_f->worker_thread;
            auto& local_queue = op_state->queues[worker_thread].data_;

            // Handle local queue first
            hpx::optional<std::uint32_t> index;
            while ((index = local_queue.template pop<Which>()))
            {
                do_work_chunk(ts, *index);
            }

            if (op_state->allow_stealing)
            {
                // Then steal from the opposite end of the neighboring queues
                static constexpr auto opposite_end =
                    hpx::concurrency::detail::opposite_end_v<Which>;

                for (std::uint32_t offset = 1;
                    offset != op_state->num_worker_threads; ++offset)
                {
                    std::size_t neighbor_thread =
                        (worker_thread + offset) % op_state->num_worker_threads;
                    auto& neighbor_queue =
                        op_state->queues[neighbor_thread].data_;

                    while (
                        (index = neighbor_queue.template pop<opposite_end>()))
                    {
                        do_work_chunk(ts, *index);
                    }
                }
            }
        }

    public:
        // Visit the values sent from the predecessor sender. This function
        // first tries to handle all chunks in the queue owned by worker_thread.
        // It then tries to steal chunks from neighboring threads.
        //
        template <typename Ts>
            requires(!std::same_as<std::decay_t<Ts>, hpx::monostate>)
        void operator()(Ts& ts) const
        {
            // schedule chunks from the end, if needed
            if (op_state->reverse_placement)
            {
                do_work<hpx::concurrency::detail::queue_end::right>(ts);
            }
            else
            {
                do_work<hpx::concurrency::detail::queue_end::left>(ts);
            }
        }
    };

    HPX_CXX_CORE_EXPORT template <typename OperationState>
    struct set_value_end_loop_visitor
    {
        OperationState* const op_state;

        [[noreturn]] void operator()(hpx::monostate) const noexcept
        {
            HPX_UNREACHABLE;
        }

        // Visit the values sent from the predecessor sender. This function is
        // called once all worker threads have processed their chunks and the
        // connected receiver should be signaled.
        //
        template <typename Ts>
            requires(!std::same_as<std::decay_t<Ts>, hpx::monostate>)
        void operator()(Ts&& ts) const
        {
            hpx::invoke_fused(
                hpx::bind_front(hpx::execution::experimental::set_value,
                    HPX_MOVE(op_state->receiver)),
                HPX_FORWARD(Ts, ts));
        }
    };

    // This struct encapsulates the work done by one worker thread.
    HPX_CXX_CORE_EXPORT template <typename OperationState>
    struct task_function
    {
        OperationState* const op_state;
        std::uint32_t const worker_thread;

        // Visit the values sent by the predecessor sender.
        void do_work() const
        {
            auto visitor =
                set_value_loop_visitor<OperationState>{op_state, this};
            hpx::visit(HPX_MOVE(visitor), op_state->ts);
        }

        // Store an exception and mark that an exception was thrown in the
        // operation state. This function assumes that there is a current
        // exception.
        template <typename Exception>
        void store_exception(Exception e) const
        {
            // NOLINTNEXTLINE(bugprone-throw-keyword-missing)
            op_state->exceptions.add(HPX_MOVE(e));
        }

        // Finish the work for one worker thread. If this is not the last worker
        // thread to finish, it will only decrement the counter. If it is the
        // last thread it will call set_error if there is an exception.
        // Otherwise, it will call set_value on the connected receiver.
        void finish() const
        {
            if (op_state->tasks_remaining.data_.fetch_sub(
                    1, std::memory_order_acq_rel) == 1)
            {
                if (op_state->bad_alloc_thrown.load(std::memory_order_relaxed))
                {
                    try
                    {
                        throw std::bad_alloc();
                    }
                    catch (...)
                    {
                        hpx::execution::experimental::set_error(
                            HPX_MOVE(op_state->receiver),
                            std::current_exception());
                    }
                }
                else if (op_state->exceptions.size() != 0)
                {
                    hpx::execution::experimental::set_error(
                        HPX_MOVE(op_state->receiver),
                        hpx::detail::construct_lightweight_exception(
                            HPX_MOVE(op_state->exceptions)));
                }
                else
                {
                    auto visitor =
                        set_value_end_loop_visitor<OperationState>{op_state};
                    hpx::visit(HPX_MOVE(visitor), HPX_MOVE(op_state->ts));
                }
            }
        }

        // Entry point for the worker thread. It will attempt to do its local
        // work, catch any exceptions, and then call set_value or set_error on
        // the connected receiver.
        void operator()() const
        {
            try
            {
                do_work();
            }
            catch (std::bad_alloc const&)
            {
                op_state->bad_alloc_thrown = true;
            }
            catch (...)
            {
                store_exception(std::current_exception());
            }

            finish();
        }
    };

    ///////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename OperationState, typename F,
        typename Shape, typename Receiver>
    struct bulk_receiver
    {
        using receiver_concept = hpx::execution::experimental::receiver_t;
        OperationState* op_state;

        using env_type = decltype(hpx::execution::experimental::get_env(
            std::declval<std::decay_t<Receiver> const&>()));

        env_type get_env() const noexcept;

        template <typename E>
        void set_error(E&& e) & noexcept
        {
            hpx::execution::experimental::set_error(
                HPX_MOVE(op_state->receiver), HPX_FORWARD(E, e));
        }

        template <typename E>
        void set_error(E&& e) && noexcept
        {
            static_cast<bulk_receiver&>(*this).set_error(HPX_FORWARD(E, e));
        }

        void set_stopped() & noexcept
        {
            hpx::execution::experimental::set_stopped(
                HPX_MOVE(op_state->receiver));
        }

        void set_stopped() && noexcept
        {
            static_cast<bulk_receiver&>(*this).set_stopped();
        }

        // Initialize a queue for a worker thread.
        void init_queue_depth_first(std::size_t const worker_thread,
            std::uint64_t const size, std::size_t num_threads) noexcept
        {
            auto& queue = op_state->queues[worker_thread].data_;
            auto const part_begin = (worker_thread * size) / num_threads;
            auto const part_end = ((worker_thread + 1) * size) / num_threads;

            HPX_ASSERT_MSG(
                size <= static_cast<std::size_t>(
                            (std::numeric_limits<std::uint32_t>::max)()),
                "init_queue_depth_first: ranges larger than "
                "UINT32_MAX are not supported");

            queue.reset(static_cast<std::uint32_t>(part_begin),
                static_cast<std::uint32_t>(part_end));
        }

        void init_queue_breadth_first(std::size_t const worker_thread,
            std::uint64_t const size, std::size_t num_threads) noexcept
        {
            auto& queue = op_state->queues[worker_thread].data_;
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

        // Spawn a task which will process a number of chunks. If the queue
        // contains no chunks no task will be spawned.
        template <typename Task>
        void do_work_task(Task&& task_f) const
        {
            std::uint32_t const worker_thread = task_f.worker_thread;
            auto& queue = op_state->queues[worker_thread].data_;
            if (queue.empty())
            {
                // If the queue is empty we don't spawn a task. We only signal
                // that this "task" is ready.
                task_f.finish();
                return;
            }

            auto hint =
                hpx::execution::experimental::get_hint(op_state->scheduler);
            if (hint.mode() == hpx::threads::thread_schedule_hint_mode::none &&
                hint.hint == -1)
            {
                // apply hint if none was given
                hint.schedule_hint(worker_thread + op_state->first_thread);

                auto policy = hpx::execution::experimental::with_hint(
                    op_state->scheduler.policy(), hint);

                op_state->scheduler.execute(HPX_FORWARD(Task, task_f), policy);
            }
            else
            {
                op_state->scheduler.execute(HPX_FORWARD(Task, task_f));
            }
        }

        // Do the work on the worker thread that called set_value from the
        // predecessor sender. This thread participates in the work and does not
        // need a new task since it already runs on a task.
        template <typename Task>
        void do_work_local(Task&& task_f) const
        {
#if defined(HPX_HAVE_THREAD_DESCRIPTION)
            if (char const* scheduler_annotation =
                    hpx::execution::experimental::get_annotation(
                        op_state->scheduler))
            {
                hpx::scoped_annotation ann(scheduler_annotation);
                task_f();
            }
            else
#endif
            {
                hpx::scoped_annotation ann(op_state->f);
                task_f();
            }
        }

        using range_value_type =
            hpx::traits::iter_value_t<std::ranges::iterator_t<Shape>>;

        template <typename... Ts>
        void execute(Ts&&... ts)
        {
            // Keep sizes wider than size_t on 32-bit targets.
            auto const shape_size = [&]() -> std::uintmax_t {
                if constexpr (std::ranges::sized_range<Shape>)
                    return static_cast<std::uintmax_t>(
                        std::ranges::size(op_state->shape));
                else
                    return static_cast<std::uintmax_t>(
                        std::ranges::distance(op_state->shape));
            }();
            // Don't spawn tasks if there is no work to be done
            auto const size = checked_bulk_scheduler_shape_size(shape_size);
            if (size == 0)
            {
                hpx::execution::experimental::set_value(
                    HPX_MOVE(op_state->receiver), HPX_FORWARD(Ts, ts)...);
                return;
            }

            // Calculate chunk size based on execution mode and sequential policy
            std::uint32_t chunk_size;

            // For sequential policy: single chunk covering entire range
            if constexpr (!OperationState::is_parallel)
            {
                if constexpr (OperationState::is_chunked)
                {
                    chunk_size = size;
                }
                else
                {
                    chunk_size = 1;
                }
                op_state->num_worker_threads = 1;
            }
            else if constexpr (OperationState::is_chunked)
            {
                // One large chunk per worker thread: minimises queue overhead
                // and maximises locality for memory-bound work.
                chunk_size = get_bulk_scheduler_chunk_size_chunked(
                    static_cast<std::uint32_t>(op_state->num_worker_threads),
                    size);
            }
            else
            {
                chunk_size = get_bulk_scheduler_chunk_size(
                    static_cast<std::uint32_t>(op_state->num_worker_threads),
                    size);
            }

            if constexpr (OperationState::is_unsequenced &&
                OperationState::is_parallel)
            {
                chunk_size = align_chunk_for_vectorization(chunk_size, size);
            }

            auto const num_chunks =
                get_bulk_scheduler_num_chunks(size, chunk_size);

            // launch only as many tasks as we have chunks
            std::size_t const num_pus = op_state->num_worker_threads;
            if constexpr (!OperationState::is_parallel)
            {
                // Sequential: force single task execution
                op_state->tasks_remaining.data_.store(
                    1, std::memory_order_relaxed);
                op_state->pu_mask = detail::limit_mask(op_state->pu_mask, 1);
            }
            else if (num_chunks <
                static_cast<std::uint32_t>(op_state->num_worker_threads))
            {
                op_state->num_worker_threads = num_chunks;
                op_state->tasks_remaining.data_.store(
                    num_chunks, std::memory_order_relaxed);
                op_state->pu_mask =
                    detail::limit_mask(op_state->pu_mask, num_chunks);
            }

            op_state->size = size;
            op_state->chunk_size = chunk_size;

            HPX_ASSERT(hpx::threads::count(op_state->pu_mask) ==
                op_state->num_worker_threads);

            // Store sent values in the operation state
            op_state->ts.template emplace<hpx::tuple<Ts...>>(
                HPX_FORWARD(Ts, ts)...);

            // thread placement
            hpx::threads::thread_schedule_hint const hint =
                hpx::execution::experimental::get_hint(op_state->scheduler);

            using placement = hpx::threads::thread_placement_hint;

            // Initialize the queues for all worker threads so that worker
            // threads can start stealing immediately when they start.
            for (std::uint32_t worker_thread = 0;
                worker_thread != op_state->num_worker_threads; ++worker_thread)
            {
                if (hint.placement_mode() == placement::breadth_first ||
                    hint.placement_mode() == placement::breadth_first_reverse)
                {
                    init_queue_breadth_first(worker_thread, num_chunks,
                        op_state->num_worker_threads);
                }
                else
                {
                    // the default for this scheduler is depth-first placement
                    init_queue_depth_first(worker_thread, num_chunks,
                        op_state->num_worker_threads);
                }
            }

            // Spawn the worker threads for all except the local queue.
            auto const& rp = hpx::resource::get_partitioner();

            auto local_worker_thread =
                static_cast<std::uint32_t>(hpx::get_local_worker_thread_num());

            std::uint32_t worker_thread = 0;
            bool main_thread_ok = false;
            std::size_t main_pu_num;
            if (local_worker_thread != static_cast<std::uint32_t>(-1))
            {
                main_pu_num = rp.get_pu_num(local_worker_thread);
            }
            else
            {
                main_pu_num = hpx::threads::find_first(op_state->pu_mask);
            }
            if (!hpx::threads::test(op_state->pu_mask, main_pu_num) ||
                op_state->num_worker_threads == 1)
            {
                main_thread_ok = true;
                local_worker_thread = worker_thread++;
                main_pu_num =
                    rp.get_pu_num(local_worker_thread + op_state->first_thread);
            }

            op_state->reverse_placement =
                hint.placement_mode() == placement::depth_first_reverse ||
                hint.placement_mode() == placement::breadth_first_reverse;
            op_state->allow_stealing =
                !hpx::threads::do_not_share_function(hint.sharing_mode());

            for (std::uint32_t pu = 0;
                worker_thread != op_state->num_worker_threads && pu != num_pus;
                ++pu)
            {
                std::size_t pu_num = rp.get_pu_num(pu + op_state->first_thread);

                // The queue for the local thread is handled later inline.
                if (!main_thread_ok && pu == local_worker_thread)
                {
                    // the initializing thread is expected to participate in
                    // evaluating parallel regions
                    HPX_ASSERT(hpx::threads::test(op_state->pu_mask, pu_num));
                    main_thread_ok = true;
                    local_worker_thread = worker_thread++;
                    main_pu_num = rp.get_pu_num(
                        local_worker_thread + op_state->first_thread);
                    continue;
                }

                // don't double-book core that runs main thread
                if (main_thread_ok && main_pu_num == pu_num)
                {
                    continue;
                }

                // create an HPX thread only for cores in the given PU-mask
                if (!hpx::threads::test(op_state->pu_mask, pu_num))
                {
                    continue;
                }

                // Schedule task for this worker thread
                do_work_task(
                    task_function<OperationState>{op_state, worker_thread});

                ++worker_thread;
            }

            // there have to be as many HPX threads as there are set bits in
            // the PU-mask
            HPX_ASSERT(worker_thread == op_state->num_worker_threads);

            // Handle the queue for the local thread.
            if (main_thread_ok)
            {
                do_work_local(task_function<OperationState>{
                    this->op_state, local_worker_thread});
            }
        }

        // f is called as an lvalue (see do_work_chunk)
        template <typename... Ts>
            requires((OperationState::is_chunked &&
                         std::invocable<F&, range_value_type, range_value_type,
                             std::add_lvalue_reference_t<Ts>...>) ||
                (!OperationState::is_chunked &&
                    std::invocable<F&, range_value_type,
                        std::add_lvalue_reference_t<Ts>...>) )
        void set_value(Ts&&... ts) & noexcept
        {
            hpx::detail::try_catch_exception_ptr(
                [&]() { this->execute(HPX_FORWARD(Ts, ts)...); },
                [&](std::exception_ptr ep) {
                    hpx::execution::experimental::set_error(
                        HPX_MOVE(op_state->receiver), HPX_MOVE(ep));
                });
        }

        // f is called as an lvalue (see do_work_chunk)
        template <typename... Ts>
            requires((OperationState::is_chunked &&
                         std::invocable<F&, range_value_type, range_value_type,
                             std::add_lvalue_reference_t<Ts>...>) ||
                (!OperationState::is_chunked &&
                    std::invocable<F&, range_value_type,
                        std::add_lvalue_reference_t<Ts>...>) )
        void set_value(Ts&&... ts) && noexcept
        {
            static_cast<bulk_receiver&>(*this).set_value(
                HPX_FORWARD(Ts, ts)...);
        }
    };

    // This sender represents bulk work that will be performed using the
    // thread_pool_scheduler.
    //
    // The work is chunked into a number of chunks larger than the number of
    // worker threads available on the underlying thread pool. The chunks are
    // then assigned to worker thread-specific thread-safe index queues. One HPX
    // thread is spawned for each underlying worker (OS) thread. The HPX thread
    // is responsible for work in one queue. If the queue is empty, no HPX
    // thread will be spawned. Once the HPX thread has finished working on its
    // own queue, it will attempt to steal work from other queues.
    //
    // Since predecessor sender must complete on an HPX thread (the completion
    // scheduler is a thread_pool_scheduler; otherwise the customization defined
    // in this file is not chosen) it will be reused as one of the worker
    // threads.
    //
    HPX_CXX_CORE_EXPORT template <typename Policy, typename Sender,
        typename Shape, typename F, bool IsChunked, bool IsParallel,
        bool IsUnsequenced>
    class thread_pool_bulk_sender
    {
    private:
        thread_pool_policy_scheduler<Policy> scheduler;
        HPX_NO_UNIQUE_ADDRESS std::decay_t<Sender> sender;
        HPX_NO_UNIQUE_ADDRESS std::decay_t<Shape> shape;
        HPX_NO_UNIQUE_ADDRESS std::decay_t<F> f;
        hpx::threads::mask_type pu_mask;

    public:
        template <typename Sender_, typename Shape_, typename F_>
        thread_pool_bulk_sender(thread_pool_policy_scheduler<Policy> scheduler,
            Sender_&& sender, Shape_&& shape, F_&& f,
            hpx::threads::mask_rvref_type pu_mask)
          : scheduler(HPX_MOVE(scheduler))
          , sender(HPX_FORWARD(Sender_, sender))
          , shape(HPX_FORWARD(Shape_, shape))
          , f(HPX_FORWARD(F_, f))
          , pu_mask(HPX_MOVE(pu_mask))
        {
        }

        template <typename Sender_, typename Shape_, typename F_>
        thread_pool_bulk_sender(thread_pool_policy_scheduler<Policy> sched,
            Sender_&& sender, Shape_&& shape, F_&& f)
          : scheduler(HPX_MOVE(sched))
          , sender(HPX_FORWARD(Sender_, sender))
          , shape(HPX_FORWARD(Shape_, shape))
          , f(HPX_FORWARD(F_, f))
          , pu_mask(
                detail::full_mask(worker_range(this->scheduler).first_thread,
                    worker_range(this->scheduler).num_threads))
        {
        }

        thread_pool_bulk_sender(thread_pool_bulk_sender&&) = default;
        thread_pool_bulk_sender(thread_pool_bulk_sender const&) = default;
        thread_pool_bulk_sender& operator=(thread_pool_bulk_sender&&) = default;
        thread_pool_bulk_sender& operator=(
            thread_pool_bulk_sender const&) = default;

        using sender_concept = hpx::execution::experimental::sender_t;

        template <typename Self, typename Env>
        static consteval auto get_completion_signatures() noexcept
            -> decltype(hpx::execution::experimental::
                    transform_completion_signatures(
                        hpx::execution::experimental::
                            completion_signatures_of_t<Sender, Env>{},
                        hpx::execution::experimental::keep_completion<
                            hpx::execution::experimental::set_value_t>{},
                        hpx::execution::experimental::keep_completion<
                            hpx::execution::experimental::set_error_t>{},
                        hpx::execution::experimental::keep_completion<
                            hpx::execution::experimental::set_stopped_t>{},
                        hpx::execution::experimental::completion_signatures<
                            hpx::execution::experimental::set_error_t(
                                std::exception_ptr)>{}))
        {
            return {};
        }

        struct env
        {
            std::decay_t<Sender> const& pred_snd;
            thread_pool_policy_scheduler<Policy> const& sch;

            constexpr auto query(
                hpx::execution::experimental::get_completion_scheduler_t<
                    hpx::execution::experimental::set_value_t>) const noexcept
            {
                return sch;
            }

            template <typename CPO>
                requires(meta::value<meta::one_of<CPO,
                        hpx::execution::experimental::set_value_t>>)
            friend constexpr auto query(
                hpx::execution::experimental::get_completion_scheduler_t<CPO>,
                env const& e, auto&&...) noexcept
            {
                return e.sch;
            }

            template <typename CPO>
                requires(meta::value<meta::one_of<CPO,
                             hpx::execution::experimental::set_error_t,
                             hpx::execution::experimental::set_stopped_t>> &&
                    hpx::execution::experimental::detail::
                        has_completion_scheduler_v<CPO, std::decay_t<Sender>>)
            friend constexpr auto query(
                hpx::execution::experimental::get_completion_scheduler_t<CPO>
                    tag,
                env const& e, auto&&...) noexcept
            {
                return tag(hpx::execution::experimental::get_env(e.pred_snd));
            }

            // P3826R5: report the completion domain for this bulk sender
            template <typename CPO>
            auto query(
                hpx::execution::experimental::get_completion_domain_t<CPO>)
                const noexcept
            {
                return sch.query(
                    hpx::execution::experimental::get_completion_domain_t<
                        CPO>{});
            }

            // P2300 get_allocator query
            constexpr auto query(
                hpx::execution::experimental::get_allocator_t) const noexcept
            {
                return std::allocator<std::byte>{};
            }
        };

        // It may also be correct to forward the entire env of the
        // pred. sender.
        constexpr auto get_env() const noexcept
        {
            return env{sender, scheduler};
        }

    private:
        // the workers of the scheduler that run the operation, see
        // get_bulk_worker_range
        static detail::bulk_worker_range worker_range(
            thread_pool_policy_scheduler<Policy> const& sched)
        {
            return detail::get_bulk_worker_range(
                sched.query(hpx::execution::experimental::get_first_core_t{}),
                sched.query(
                    hpx::execution::experimental::processing_units_count_t{},
                    hpx::execution::experimental::null_parameters,
                    hpx::chrono::null_duration, 0));
        }

        template <typename Receiver>
        struct operation_state
        {
            static constexpr bool is_chunked = IsChunked;
            static constexpr bool is_parallel = IsParallel;
            static constexpr bool is_unsequenced = IsUnsequenced;

            using operation_state_type =
                hpx::execution::experimental::connect_result_t<Sender,
                    bulk_receiver<operation_state, F, Shape, Receiver>>;

            thread_pool_policy_scheduler<Policy> scheduler;
            HPX_NO_UNIQUE_ADDRESS std::decay_t<Receiver> receiver;
            operation_state_type op_state;
            std::size_t first_thread;
            std::size_t num_worker_threads;
            std::size_t size = 0;
            std::uint32_t chunk_size = 0;
            bool reverse_placement = false;
            bool allow_stealing = false;
            hpx::threads::mask_type pu_mask;

            std::vector<hpx::util::cache_aligned_data<
                hpx::concurrency::detail::non_contiguous_index_queue<>>>
                queues;

            HPX_NO_UNIQUE_ADDRESS std::decay_t<Shape> shape;
            HPX_NO_UNIQUE_ADDRESS std::decay_t<F> f;
            hpx::util::cache_aligned_data<std::atomic<std::size_t>>
                tasks_remaining;

            // the environment the predecessor sees: bulk_receiver forwards
            // the one of the receiver
            using value_types = value_types_of_t<Sender,
                hpx::execution::experimental::env_of_t<std::decay_t<Receiver>>,
                decayed_tuple, hpx::variant>;
            hpx::util::detail::prepend_t<value_types, hpx::monostate> ts;
            std::atomic<bool> bad_alloc_thrown{false};
            hpx::exception_list exceptions;

            template <typename Scheduler_, typename Sender_, typename Shape_,
                typename F_, typename Receiver_>
            operation_state(Scheduler_&& scheduler_, Sender_&& sender,
                Shape_&& shape, F_&& f, hpx::threads::mask_type pumask,
                Receiver_&& receiver)
              : scheduler(HPX_FORWARD(Scheduler_, scheduler_))
              , receiver(HPX_FORWARD(Receiver_, receiver))
              , op_state(hpx::execution::experimental::connect(
                    HPX_FORWARD(Sender_, sender),
                    bulk_receiver<operation_state, F, Shape, Receiver>{this}))
              , first_thread(worker_range(scheduler).first_thread)
              , num_worker_threads(worker_range(scheduler).num_threads)
              , pu_mask(HPX_MOVE(pumask))
              , queues(num_worker_threads)
              , shape(HPX_FORWARD(Shape_, shape))
              , f(HPX_FORWARD(F_, f))
            {
                tasks_remaining.data_.store(
                    num_worker_threads, std::memory_order_relaxed);
                HPX_ASSERT(hpx::threads::count(pu_mask) == num_worker_threads);
            }

            void start() & noexcept
            {
                // Only stop when the predecessor advertises stopped
                // completion. Otherwise the surrounding sender's operation
                // state may not have storage for that completion.
                if constexpr (stdexec::sends_stopped<Sender,
                                  hpx::execution::experimental::env_of_t<
                                      std::decay_t<Receiver>>>)
                {
                    auto stop_token =
                        stdexec::get_stop_token(stdexec::get_env(receiver));
                    if (stop_token.stop_requested())
                    {
                        stdexec::set_stopped(HPX_MOVE(receiver));
                        return;
                    }
                }
                hpx::execution::experimental::start(op_state);
            }
        };

    public:
        template <typename Receiver>
        operation_state<std::decay_t<Receiver>> connect(Receiver&& receiver) &&
        {
            return operation_state<std::decay_t<Receiver>>{HPX_MOVE(scheduler),
                HPX_MOVE(sender), HPX_MOVE(shape), HPX_MOVE(f),
                HPX_MOVE(pu_mask), HPX_FORWARD(Receiver, receiver)};
        }

        template <typename Receiver>
        operation_state<std::decay_t<Receiver>> connect(Receiver&& receiver) &
        {
            return operation_state<std::decay_t<Receiver>>{scheduler, sender,
                shape, f, pu_mask, HPX_FORWARD(Receiver, receiver)};
        }
    };

    template <typename OperationState, typename F, typename Shape,
        typename Receiver>
    inline auto bulk_receiver<OperationState, F, Shape, Receiver>::get_env()
        const noexcept -> env_type
    {
        return hpx::execution::experimental::get_env(op_state->receiver);
    }
}    // namespace hpx::execution::experimental::detail

// Bulk operations are customized through the domain system in
// thread_pool_scheduler.hpp. thread_pool_domain<Policy> intercepts bulk
// operations and creates thread_pool_bulk_sender instances.

// A worker's task runs its share of the elements of the shape, calling the
// bulk function for each of them (bulk_chunked passes a range of them to a
// call), so its size is derived from the size of that function.
template <typename OperationState, hpx::threads::task_size Size>
struct hpx::traits::get_task_size<
    hpx::execution::experimental::detail::task_function<OperationState>, Size>
{
    static constexpr threads::task_size value = Size;

    [[nodiscard]] static constexpr threads::task_size call(
        hpx::execution::experimental::detail::task_function<
            OperationState> const& f) noexcept
    {
        using function_type = std::decay_t<decltype(f.op_state->f)>;

        std::size_t const num_threads = f.op_state->num_worker_threads;
        std::size_t const size = f.op_state->size;
        std::size_t const calls =
            num_threads == 0 ? size : (size + num_threads - 1) / num_threads;

        threads::task_size const derived = threads::bulk_task_size(
            get_task_size<function_type>::call(f.op_state->f), calls);
        return derived == threads::task_size::unknown ? Size : derived;
    }
};
