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
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/coroutines.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/memory.hpp>
#include <hpx/modules/resource_partitioner.hpp>
#include <hpx/modules/threading.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tracing.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <exception>
#include <new>
#include <ranges>
#include <utility>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::parallel::execution::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The part of a worker thread's task that doesn't depend on the kind of
    // work: handling exceptions, and finishing.
    //
    // Derived provides
    //   template <queue_end Which> void do_work(std::uint32_t& done) const;
    //   template <queue_end Which> void skip_work(std::uint32_t& done) const
    //       noexcept;
    // which run the work of the worker (or count it as done after an
    // exception) and count the work items they take in done.
    template <typename Derived, typename SharedState>
    struct index_queue_worker
    {
        // not const, so that the task is moved, not copied, when it is
        // handed to the new thread
        hpx::intrusive_ptr<SharedState> state;
        std::uint32_t const worker_thread;
        bool const reverse_placement;
        bool const allow_stealing;

        // Finish the work for one worker thread, which has taken done work
        // items.
        void finish(std::uint32_t const done,
            std::uint32_t const caller_credit) const noexcept
        {
            HPX_TRACING_MARK_EVENT("finish");

            state->finish_work(std::uint64_t(done) + caller_credit);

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
        // work, catch any exceptions, and then count its work as finished,
        // together with the credit of the caller if it runs on the caller's
        // thread.
        void operator()(std::uint32_t const caller_credit = 0) const noexcept
        {
            using hpx::concurrency::detail::queue_end;

            std::uint32_t done = 0;
            try
            {
                // Execute task function
                if (reverse_placement)
                {
                    // schedule work from the end, if needed
                    derived().template do_work<queue_end::right>(done);
                }
                else
                {
                    derived().template do_work<queue_end::left>(done);
                }
            }
            catch (std::bad_alloc const&)
            {
                state->bad_alloc_thrown = true;
                skip_own_work(done);
            }
            catch (...)
            {
                state->store_exception(std::current_exception());
                skip_own_work(done);
            }

            finish(done, caller_credit);
        }

    private:
        Derived const& derived() const noexcept
        {
            return static_cast<Derived const&>(*this);
        }

        void skip_own_work(std::uint32_t& done) const noexcept
        {
            using hpx::concurrency::detail::queue_end;
            if (reverse_placement)
            {
                derived().template skip_work<queue_end::right>(done);
            }
            else
            {
                derived().template skip_work<queue_end::left>(done);
            }
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // The part of the state of a bulk operation that doesn't depend on the
    // kind of work: it is the shared state of the returned future, places the
    // worker threads, spawns their tasks, counts the finished work, and
    // collects exceptions.
    //
    // Derived provides
    //   auto make_task(std::uint32_t worker_thread, bool reverse_placement,
    //       bool allow_stealing);
    //   bool has_work(std::uint32_t worker_thread) const noexcept;
    //   void skip_queues(std::uint32_t first, std::uint32_t last) noexcept;
    //   void set_result() noexcept;
    // make_task creates the task of a worker thread (it adopts a reference to
    // the state). has_work tells whether a worker thread needs a task.
    // skip_queues counts the work of worker threads that didn't get a task as
    // finished (with finish_work). set_result sets the value of the future
    // after all work has finished without an exception.
    template <typename Derived, bool Sync, typename Launch, typename FutureBase>
    struct index_queue_spawning_base : FutureBase
    {
    protected:
        using init_no_addref = typename FutureBase::init_no_addref;

        index_queue_spawning_base(std::size_t const first_thread_,
            std::size_t const num_threads_,
            std::size_t const available_threads_, Launch l,
            hpx::threads::mask_cref_type mask) noexcept
          : FutureBase(init_no_addref{})
          , first_thread(static_cast<std::uint32_t>(first_thread_))
          , num_threads(static_cast<std::uint32_t>(num_threads_))
          , available_threads(
                (std::min) (static_cast<std::uint32_t>(available_threads_),
                    num_threads))
          , pool_threads(static_cast<std::uint32_t>(available_threads_))
          , policy(HPX_MOVE(l))
          , pu_mask(mask)
        {
            HPX_ASSERT(hpx::threads::count(pu_mask) == available_threads);
        }

        // The worker thread of the pool for the given number of a worker of
        // the operation: the executor's cores start at first_thread and wrap
        // around at the end of the pool, as in parallel_executor::pu_mask.
        HPX_FORCEINLINE constexpr std::uint32_t pool_worker(
            std::uint32_t const pu) const noexcept
        {
            return (pu + first_thread) % pool_threads;
        }

        HPX_FORCEINLINE constexpr std::uint32_t wrapped_pu_num(
            std::uint32_t pu, bool const needs_wraparound) const noexcept
        {
            if (!needs_wraparound || pu < available_threads)
            {
                return pu;
            }

            while (pu >= available_threads)
            {
                pu -= available_threads;
            }
            return pu;
        }

        // The mask of the first num_threads workers of the operation: the
        // processing units of the worker threads of the pool that spawn
        // assigns to them (see pool_worker). The lowest processing units of
        // the mask are other ones if the executor's cores wrap around.
        hpx::threads::mask_type limit_mask(
            std::uint32_t const num_threads) const
        {
            auto mask = hpx::threads::mask_type();
            hpx::threads::resize(mask, hpx::threads::hardware_concurrency());

            auto const& rp = hpx::resource::get_partitioner();
            std::ranges::for_each(
                std::views::iota(std::uint32_t(0), num_threads),
                [&](std::uint32_t const pu) {
                    hpx::threads::set(mask, rp.get_pu_num(pool_worker(pu)));
                });
            return mask;
        }

        // Use only as many worker threads as there are work items.
        void limit_threads(std::uint32_t const work_items)
        {
            if (work_items < num_threads)
            {
                num_threads = work_items;
                pu_mask = limit_mask(work_items);

                available_threads = (std::min) (available_threads, num_threads);
            }

            HPX_ASSERT(hpx::threads::count(pu_mask) == available_threads);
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

        // Spawn a task for a worker thread, unless the worker thread has no
        // work (checked only if check_work is set): then the task is
        // destroyed, which releases its reference.
        template <typename Policy, typename Task>
        void do_work_task(Policy&& post_policy,
            hpx::threads::thread_description const& desc,
            threads::thread_pool_base* pool, Task&& task_f,
            bool const check_work = true) const
        {
            std::uint32_t const worker_thread = task_f.worker_thread;
            if (check_work && !derived().has_work(worker_thread))
            {
                return;
            }

            // launch task on new HPX-thread
            auto hint = hpx::execution::experimental::get_hint(policy);
            if (hint.mode() == hpx::threads::thread_schedule_hint_mode::none &&
                hint.hint == -1)
            {
                // apply hint if none was given
                hint.mode(hpx::threads::thread_schedule_hint_mode::thread);
                hint.hint =
                    static_cast<std::int16_t>(pool_worker(worker_thread));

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
                store_exception(std::current_exception());
            }
        }

        // Spawn the tasks of the worker threads, and run (or spawn) the task of
        // the calling thread. num_pus is the number of worker threads before
        // limit_threads. The caller holds one work item (its credit) in
        // work_remaining until it can no longer store an exception, so that
        // the operation can't complete before.
        void spawn(hpx::threads::thread_description const& desc,
            threads::thread_pool_base* pool, std::uint32_t const num_pus)
        {
            hpx::threads::thread_schedule_hint const hint =
                hpx::execution::experimental::get_hint(policy);

            using placement = hpx::threads::thread_placement_hint;

            // Spawn the worker threads for all except the local queue.
            auto local_worker_thread =
                static_cast<std::uint32_t>(hpx::get_local_worker_thread_num());
            std::uint32_t worker_thread = 0;
            bool main_thread_ok = false;

            bool const needs_wraparound =
                num_threads > available_threads || first_thread != 0;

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
                main_pu_num = rp.get_pu_num(pool_worker(local_worker_thread));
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
            // A task that isn't spawned because it has no work releases its
            // reference when it is destroyed.
            HPX_ASSERT(this->count_ == 1);
            this->count_.store(
                static_cast<long>(num_threads) + 1, std::memory_order_release);
            std::uint32_t adopted = 0;
            bool main_pu_skipped = false;

            try
            {
                for (std::uint32_t pu = 0;
                    worker_thread != num_threads && pu != num_pus; ++pu)
                {
                    std::size_t const pu_num = rp.get_pu_num(pool_worker(pu));

                    // The queue for the local thread is handled later inline.
                    if (!main_thread_ok && pu == local_worker_thread &&
                        allow_stealing)
                    {
                        // The initializing thread is expected to participate
                        // in evaluating parallel regions, but only if
                        // stealing is allowed.
                        HPX_ASSERT(hpx::threads::test(pu_mask, pu_num));
                        main_thread_ok = true;
                        local_worker_thread = worker_thread++;
                        main_pu_num =
                            rp.get_pu_num(pool_worker(local_worker_thread));
                        main_pu_skipped = true;
                        continue;
                    }

                    // don't double-book the core that runs the main thread
                    if (main_thread_ok && !main_pu_skipped &&
                        main_pu_num == pu_num)
                    {
                        main_pu_skipped = true;
                        continue;
                    }

                    // create an HPX thread only for cores in the given PU-mask
                    if (!hpx::threads::test(pu_mask, pu_num))
                    {
                        continue;
                    }

                    // Schedule task for this worker thread
                    ++adopted;
                    do_work_task(post_policy, desc, pool,
                        derived().make_task(
                            worker_thread, reverse_placement, allow_stealing));

                    ++worker_thread;
                }

                // there have to be as many HPX threads as there are set bits
                // in the PU-mask
                HPX_ASSERT(worker_thread == num_threads);
            }
            catch (...)
            {
                // The tasks already spawned run, and the caller waits for
                // them. The work of the queues without a task is counted as
                // done, so that the operation completes. The local queue, if
                // it has been assigned, is not one of them.
                store_current_exception();
                derived().skip_queues(worker_thread, num_threads);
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

            bool caller_credit_released = false;

            // the main thread should have been associated with a queue
            if (main_thread_ok)
            {
                // Handle the queue for the local thread.
                auto local_task = derived().make_task(
                    local_worker_thread, reverse_placement, allow_stealing);

                if constexpr (Sync)
                {
                    // execute directly, if non-async. If the worker has no
                    // work we don't execute the task: it has nothing to count.
                    if (derived().has_work(local_worker_thread))
                    {
                        // Count the caller's credit with the local work.
                        local_task(1);
                        caller_credit_released = true;
                    }
                }
                else
                {
                    try
                    {
                        do_work_task(prepare_launch_policy(true), desc, pool,
                            HPX_MOVE(local_task));
                    }
                    catch (...)
                    {
                        store_current_exception();
                        derived().skip_queues(
                            local_worker_thread, local_worker_thread + 1);
                    }
                }
            }

            // release the work item this thread holds
            if (!caller_credit_released)
            {
                finish_work(1);
            }
        }

    public:
        // Store an exception and mark that an exception was thrown in the
        // operation state. Storing allocates: if that fails, the operation
        // reports bad_alloc instead.
        void store_exception(std::exception_ptr e) noexcept
        {
            try
            {
                exceptions.add(HPX_MOVE(e));
            }
            catch (...)
            {
                bad_alloc_thrown = true;
            }
        }

        // Count done work items as finished. The operation completes once all
        // of its work is done, so it doesn't wait for a worker thread that
        // started only after the other workers took all of its work: that
        // thread finds nothing to do. The caller that finishes the last work
        // items calls set_exception if there is an exception, otherwise
        // Derived::set_result.
        void finish_work(std::uint64_t const done) noexcept
        {
            if (done == 0 ||
                work_remaining.data_.fetch_sub(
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
                derived().set_result();
            }
        }

        std::uint32_t first_thread;
        std::uint32_t num_threads;
        std::uint32_t available_threads;
        // the worker threads of the pool (available_threads before
        // limit_threads), where the executor's cores wrap around
        std::uint32_t pool_threads;
        Launch policy;
        hpx::threads::mask_type pu_mask;

        // the work items not finished yet, see finish_work (64 bits: a graph
        // may have 2^32 - 1 jobs, and the caller holds one more)
        hpx::util::cache_aligned_data<std::atomic<std::uint64_t>>
            work_remaining;

        std::atomic<bool> bad_alloc_thrown{false};
        hpx::exception_list exceptions;

    private:
        Derived& derived() noexcept
        {
            return static_cast<Derived&>(*this);
        }
        Derived const& derived() const noexcept
        {
            return static_cast<Derived const&>(*this);
        }
    };
}    // namespace hpx::parallel::execution::detail

#include <hpx/config/warnings_suffix.hpp>
