//  Copyright (c) 2023-2027 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/thread_pools/detail/background_thread.hpp>
#include <hpx/thread_pools/detail/scheduling_callbacks.hpp>
#include <hpx/thread_pools/detail/scoped_background_timer.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace hpx::threads::detail {

    ///////////////////////////////////////////////////////////////////////////
    void create_background_thread(thread_id_ref_type& background_thread,
        threads::policies::scheduler_base& scheduler_base,
        std::size_t const num_thread, scheduling_callbacks const& callbacks,
        std::shared_ptr<background_thread_flags>& background_running,
        std::int64_t& idle_loop_count)
    {
        // The background thread goes to the scheduler directly, so it misses
        // the reset scheduled_thread_pool::create_thread applies to a
        // run_as_child hint for schedulers that do not support direct
        // execution. Nothing ever waits on this thread, so ask for none
        // explicitly instead of taking the default, which can be run_as_child.
        threads::thread_schedule_hint const schedulehint(
            static_cast<std::int16_t>(num_thread),
            threads::thread_placement_hint::none,
            threads::thread_execution_hint::none);

        background_running = std::make_shared<background_thread_flags>();

        // The references captured below point into the scheduling loop of the
        // worker creating this thread. background_thread is read only by the
        // first statement of the thread function and idle_loop_count is
        // written only while background_running->running is true. After this
        // thread was given to the scheduler (see
        // call_and_create_background_thread and stop_background_thread) it may
        // run on another worker after the creating scheduling loop has exited,
        // so callbacks has to stay valid until a background_() call in flight
        // at that point returns.
        thread_init_data background_init(
            [&, background_running, keep_alive = thread_id_ref_type()](
                thread_restart_state) mutable -> thread_result_type {
                // Assigning keep_alive = background_thread; as the very first
                // statement ensures the background thread holds a
                // self-reference before the external background_thread handle
                // can be reassigned in call_and_create_background_thread,
                // preventing premature teardown of a "given back to scheduler"
                // thread.
                keep_alive = background_thread;
                while (background_running->running)
                {
                    background_running->in_round = true;
                    bool const did_work = callbacks.background_();
                    background_running->in_round = false;
                    if (did_work)
                    {
                        // we only update the idle_loop_count if
                        // background_running is true. If it was false, this
                        // task was given back to the scheduler.
                        if (background_running->running)
                        {
                            idle_loop_count = 0;
                        }
                    }

                    // Force yield... A task that was given back to the
                    // scheduler doesn't poll any more: its last yield isn't
                    // the end of a round and stays in a recording.
                    hpx::execution_base::this_thread::yield(
                        background_running->running ?
                            hpx::tracing::detail::background_work_round :
                            "background_work (given back)");
                }

                return {thread_schedule_state::terminated, invalid_thread_id};
            },
            hpx::threads::thread_description("background_work"),
            thread_priority::high_recursive, schedulehint,
            thread_stacksize::large,
            // Create in suspended state to prevent the thread from being
            // scheduled directly...
            thread_schedule_state::suspended, true, &scheduler_base);

        scheduler_base.create_thread(
            background_init, &background_thread, hpx::throws);
        HPX_ASSERT(background_thread);

        auto* thread_ptr = get_thread_id_data(background_thread);
        thread_ptr->set_is_background();

        scheduler_base.increment_background_thread_count();

        LTM_(debug).format("create_background_thread: pool({}), "
                           "scheduler({}), worker_thread({}), thread({})",
            scheduler_base.get_parent_pool(), scheduler_base, num_thread,
            thread_ptr);

        // We can now set the state to pending
        [[maybe_unused]] auto old_state =
            thread_ptr->set_state(thread_schedule_state::pending);
    }

    ///////////////////////////////////////////////////////////////////////////
    class switch_status_background
    {
    public:
        switch_status_background(
            thread_id_ref_type const& t, thread_state const prev_state) noexcept
          : thread_(get_thread_id_data(t))
          , prev_state_(prev_state)
          , next_thread_id_(nullptr)
          , need_restore_state_(
                thread_->set_state_tagged(thread_schedule_state::active,
                    prev_state_, orig_state_, std::memory_order_relaxed))
        {
        }

        switch_status_background(switch_status_background const&) = delete;
        switch_status_background(switch_status_background&&) = delete;

        switch_status_background& operator=(
            switch_status_background const&) = delete;
        switch_status_background& operator=(
            switch_status_background&&) = delete;

        ~switch_status_background()
        {
            if (need_restore_state_)
            {
                store_state(prev_state_);
            }
        }

        [[nodiscard]] constexpr bool is_valid() const noexcept
        {
            return need_restore_state_;
        }

        // allow to change the state the thread will be switched to after
        // execution
        switch_status_background& operator=(
            thread_result_type&& new_state) noexcept
        {
            prev_state_ = thread_state(
                new_state.first, prev_state_.state_ex(), prev_state_.tag() + 1);
            if (new_state.second != nullptr)
            {
                next_thread_id_ = HPX_MOVE(new_state.second);
            }
            return *this;
        }

        // Get the state this thread was in before execution (usually pending),
        // this helps to make sure no other worker-thread is started to execute
        // this HPX-thread in the meantime.
        [[nodiscard]] thread_schedule_state get_previous() const noexcept
        {
            return prev_state_.state();
        }

        // This restores the previous state, while making sure that the original
        // state has not been changed since we started executing this thread.
        // The function returns true if the state has been set, false otherwise.
        bool store_state(thread_state& newstate) noexcept
        {
            disable_restore();

            // From here on another worker may resume the thread. Release
            // everything this worker has written while it executed the thread,
            // above all the thread's saved context and its stack. This pairs
            // with the acquire of whoever reads the new state.
            if (thread_->restore_state(prev_state_, orig_state_,
                    std::memory_order_relaxed, std::memory_order_release))
            {
                newstate = prev_state_;
                return true;
            }
            return false;
        }

        // disable default handling in destructor
        void disable_restore() noexcept
        {
            need_restore_state_ = false;
        }

        [[nodiscard]] constexpr thread_id_ref_type const& get_next_thread()
            const noexcept
        {
            return next_thread_id_;
        }

        thread_id_ref_type move_next_thread() noexcept
        {
            return HPX_MOVE(next_thread_id_);
        }

    private:
        thread_data* thread_;
        thread_state prev_state_;
        thread_state orig_state_;
        thread_id_ref_type next_thread_id_;
        bool need_restore_state_;
    };

    // This function tries to invoke the background work thread. It returns
    // false when we need to give the background thread back to scheduler and
    // create a new one that is supposed to be executed inside the
    // scheduling_loop, true otherwise
    bool call_background_thread(thread_id_ref_type& background_thread,
        thread_id_ref_type& next_thrd,
        threads::policies::scheduler_base& scheduler_base,
        std::size_t const num_thread,
        [[maybe_unused]] background_work_exec_time& exec_time,
        hpx::execution_base::this_thread::detail::agent_storage*
            context_storage)
    {
        LTM_(debug).format("call_background_thread: pool({}), "
                           "scheduler({}), worker_thread({}), thread({})",
            scheduler_base.get_parent_pool(), scheduler_base, num_thread,
            get_thread_id_data(background_thread));

        if (HPX_LIKELY(background_thread))
        {
            auto* thrdptr = get_thread_id_data(background_thread);
            thread_state state = thrdptr->get_state();
            thread_schedule_state state_val = state.state();

            // we should only deal with pending here.
            HPX_ASSERT(thread_schedule_state::pending == state_val);

            // tries to set state to active (only if state is still
            // the same as 'state')
            detail::switch_status_background thrd_stat(
                background_thread, state);

            if (HPX_LIKELY(thrd_stat.is_valid() &&
                    thrd_stat.get_previous() == thread_schedule_state::pending))
            {
#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
                // measure background work duration
                background_work_duration_counter bg_work_duration(
                    exec_time.timer);
                background_exec_time_wrapper bg_exec_time(bg_work_duration);
#endif    // HPX_HAVE_BACKGROUND_THREAD_COUNTERS

                // This is a round of polling (or, rarely, the rest of one that
                // yielded in the middle). A background thread that was
                // suspended is run by the scheduler instead.
                if (!hpx::tracing::detail::omit_background_rounds())
                {
                    hpx::tracing::task_executing(thrdptr);
                }

                // invoke background thread
                {
                    // It is a task like the others: it can suspend in the
                    // middle of its work, for example in a direct action, and
                    // then continues in the scheduling loop, possibly on
                    // another worker. So its zones go on its fiber, too.
                    [[maybe_unused]] hpx::tracing::background_fiber_region fctx(
                        threads::get_fiber_region_init_data(thrdptr),
                        num_thread);

                    thrd_stat = (*thrdptr)(context_storage);
                }

                if (thread_id_ref_type next = thrd_stat.move_next_thread();
                    next && next != background_thread)
                {
                    if (!next_thrd)
                    {
                        next_thrd = HPX_MOVE(next);
                    }
                    else
                    {
                        auto* scheduler =
                            get_thread_id_data(next)->get_scheduler_base();
                        scheduler->schedule_thread(HPX_MOVE(next),
                            threads::thread_schedule_hint(
                                static_cast<std::int16_t>(num_thread)),
                            true);
                        scheduler->do_some_work(num_thread);
                    }
                }
            }
            thrd_stat.store_state(state);
            state_val = state.state();

            HPX_ASSERT(state_val != thread_schedule_state::deleted);
            if (state_val == thread_schedule_state::terminated)
            {
                hpx::tracing::task_completed(thrdptr);
            }

            if (HPX_LIKELY(state_val == thread_schedule_state::pending_boost))
            {
                [[maybe_unused]] auto old_state =
                    thrdptr->set_state(thread_schedule_state::pending);
            }
            else if (thread_schedule_state::terminated == state_val)
            {
                LTM_(debug).format(
                    "call_background_thread terminated: pool({}), "
                    "scheduler({}), worker_thread({}), thread({})",
                    scheduler_base.get_parent_pool(), scheduler_base,
                    num_thread, get_thread_id_data(background_thread));

                scheduler_base.decrement_background_thread_count();
                background_thread = thread_id_type();
            }
            else if (thread_schedule_state::suspended == state_val)
            {
                LTM_(debug).format(
                    "call_background_thread suspended: pool({}), "
                    "scheduler({}), worker_thread({}), thread({})",
                    scheduler_base.get_parent_pool(), scheduler_base,
                    num_thread, get_thread_id_data(background_thread));

                return false;
            }
        }
        return true;
    }

    ///////////////////////////////////////////////////////////////////////////
    bool call_and_create_background_thread(
        thread_id_ref_type& background_thread, thread_id_ref_type& next_thrd,
        threads::policies::scheduler_base& scheduler_base,
        std::size_t const num_thread, background_work_exec_time& exec_time,
        hpx::execution_base::this_thread::detail::agent_storage*
            context_storage,
        scheduling_callbacks const& callbacks,
        std::shared_ptr<background_thread_flags>& running,
        std::int64_t& idle_loop_count)
    {
        if (!call_background_thread(background_thread, next_thrd,
                scheduler_base, num_thread, exec_time, context_storage))
        {
            // Let the current background thread terminate as soon as possible.
            // No need to reschedule, as another thread will set it to pending
            // and schedule it back eventually
            HPX_ASSERT(background_thread);
            HPX_ASSERT(running);

            running->running = false;
            scheduler_base.decrement_background_thread_count();

            // Create a new one that will replace the current such we avoid
            // deadlock situations, if all background threads are blocked.
            create_background_thread(background_thread, scheduler_base,
                num_thread, callbacks, running, idle_loop_count);

            return true;
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    void stop_background_thread(thread_id_ref_type& background_thread,
        thread_id_ref_type& next_thrd,
        threads::policies::scheduler_base& scheduler_base,
        std::size_t const num_thread, background_work_exec_time& exec_time,
        hpx::execution_base::this_thread::detail::agent_storage*
            context_storage,
        std::shared_ptr<background_thread_flags>& running)
    {
        HPX_ASSERT(background_thread);
        HPX_ASSERT(running);
        running->running = false;

        // do background work in parcel layer and in agas
        bool const has_exited = call_background_thread(background_thread,
            next_thrd, scheduler_base, num_thread, exec_time, context_storage);

        if (!has_exited)
        {
            // The background thread was suspended in the middle of its work.
            // Whoever resumes it will schedule it as a regular thread and it
            // will exit after finishing its work, as it now sees the request
            // to exit. Stop counting it as a background thread, just like
            // call_and_create_background_thread does.
            scheduler_base.decrement_background_thread_count();
        }
        else if (background_thread &&
            get_thread_id_data(background_thread)->get_state().state() ==
                thread_schedule_state::pending)
        {
            // The background thread yielded in the middle of its work (for
            // instance while waiting for a spinlock) and has not seen the
            // request to exit yet. Dropping it here would leave that work
            // unfinished for good, so let the scheduler run it to completion
            // as a regular thread. Reading its state is safe here as the
            // thread is not in any queue, it was just run directly by this
            // worker.
            scheduler_base.decrement_background_thread_count();
            scheduler_base.schedule_thread(HPX_MOVE(background_thread),
                threads::thread_schedule_hint(
                    static_cast<std::int16_t>(num_thread)),
                true);
            scheduler_base.do_some_work(num_thread);
        }

        background_thread = thread_id_type();
        running.reset();
    }
}    // namespace hpx::threads::detail
