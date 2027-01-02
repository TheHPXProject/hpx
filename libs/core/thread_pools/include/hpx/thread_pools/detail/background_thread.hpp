//  Copyright (c) 2023-2027 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/thread_pools/detail/scheduling_callbacks.hpp>
#include <hpx/thread_pools/detail/scheduling_counters.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#endif

namespace hpx::threads::detail {

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
    HPX_CXX_CORE_EXPORT struct background_work_exec_time
    {
        explicit constexpr background_work_exec_time(
            scheduling_counters& counters) noexcept
          : timer(counters.background_work_duration_)
        {
        }

        single_writer_counter& timer;
    };
#else
    HPX_CXX_CORE_EXPORT struct background_work_exec_time
    {
        constexpr explicit background_work_exec_time(
            scheduling_counters&) noexcept
        {
        }
    };
#endif

    ///////////////////////////////////////////////////////////////////////////
    // Shared by a background thread and the worker that runs it
    HPX_CXX_CORE_EXPORT struct background_thread_flags
    {
        // reset by the worker: the thread exits after the round it is in
        bool running = true;

        // set by the thread while it is in the middle of a round of its work,
        // also while it has yielded there
        bool in_round = false;
    };

    ///////////////////////////////////////////////////////////////////////////
    // Create a new background thread
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void create_background_thread(
        thread_id_ref_type& background_thread,
        threads::policies::scheduler_base& scheduler_base,
        std::size_t num_thread, scheduling_callbacks const& callbacks,
        std::shared_ptr<background_thread_flags>& background_running,
        std::int64_t& idle_loop_count);

    ///////////////////////////////////////////////////////////////////////////
    // This function tries to invoke the background work thread. It returns
    // false when we need to give the background thread back to scheduler and
    // create a new one that is supposed to be executed inside the
    // scheduling_loop, true otherwise
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool call_background_thread(
        thread_id_ref_type& background_thread, thread_id_ref_type& next_thrd,
        threads::policies::scheduler_base& scheduler_base,
        std::size_t num_thread, background_work_exec_time& exec_time,
        hpx::execution_base::this_thread::detail::agent_storage*
            context_storage);

    ///////////////////////////////////////////////////////////////////////////
    // Call background thread and if that was suspended, create a new background
    // thread to be used instead. Returns if a new thread was created.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool call_and_create_background_thread(
        thread_id_ref_type& background_thread, thread_id_ref_type& next_thrd,
        threads::policies::scheduler_base& scheduler_base,
        std::size_t num_thread, background_work_exec_time& exec_time,
        hpx::execution_base::this_thread::detail::agent_storage*
            context_storage,
        scheduling_callbacks const& callbacks,
        std::shared_ptr<background_thread_flags>& running,
        std::int64_t& idle_loop_count);

    ///////////////////////////////////////////////////////////////////////////
    // Tell the background thread to exit and run it one last time. If it is
    // still in the middle of its work afterwards (it yielded or was suspended),
    // leave it to the scheduler to run it to completion as a regular thread.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void stop_background_thread(
        thread_id_ref_type& background_thread, thread_id_ref_type& next_thrd,
        threads::policies::scheduler_base& scheduler_base,
        std::size_t num_thread, background_work_exec_time& exec_time,
        hpx::execution_base::this_thread::detail::agent_storage*
            context_storage,
        std::shared_ptr<background_thread_flags>& running);

    ///////////////////////////////////////////////////////////////////////////
    // The background thread of one worker's scheduling loop, which runs the
    // background work (of the parcel layer and of AGAS, see
    // scheduling_callbacks::background_). It keeps what the functions above
    // need from one call to the next; the arguments that change are passed
    // to each call. A worker does background work only if its scheduler asks
    // for it, if it is one of the first max_background_threads_ workers, and
    // if there is background work at all. Otherwise all of this does nothing.
    HPX_CXX_CORE_EXPORT class background_work
    {
    public:
        background_work(threads::policies::scheduler_base& scheduler,
            std::size_t const num_thread, scheduling_callbacks const& callbacks,
            scheduling_counters& counters,
            std::int64_t& idle_loop_count) noexcept
          : scheduler_(scheduler)
          , num_thread_(num_thread)
          , callbacks_(callbacks)
          , exec_time_(counters)
          , idle_loop_count_(idle_loop_count)
          , enabled_(
                scheduler.has_scheduler_mode(
                    policies::scheduler_mode::do_background_work, num_thread) &&
                num_thread < callbacks.max_background_threads_ &&
                !callbacks.background_.empty())
        {
        }

        // The background thread refers to thread_ (see
        // create_background_thread), so this stays where it was created.
        background_work(background_work const&) = delete;
        background_work(background_work&&) = delete;
        background_work& operator=(background_work const&) = delete;
        background_work& operator=(background_work&&) = delete;

        // Whether the background thread is in the middle of a round of its
        // work, where it has yielded (for instance to wait for a spinlock).
        // Otherwise it does nothing until the next step, and stop only makes
        // it exit.
        [[nodiscard]] bool in_round() const noexcept
        {
            return thread_ != nullptr && running_->in_round;
        }

        // Creates the background thread, before the first step
        void start()
        {
            if (enabled_)
            {
                create_background_thread(thread_, scheduler_, num_thread_,
                    callbacks_, running_, idle_loop_count_);
            }
        }

        // Runs the background thread until it yields. One that was
        // suspended in the middle of its work is left to the scheduler and
        // replaced by a new one (see call_and_create_background_thread).
        // phase says whether the worker found no work in its last round or
        // has run max_busy_loop_count threads since its last empty round
        // (see scheduler_base::may_poll_network).
        void step(thread_id_ref_type& next_thrd,
            hpx::execution_base::this_thread::detail::agent_storage*
                context_storage,
            policies::background_phase const phase)
        {
            if (enabled_)
            {
                scheduler_.set_background_phase(num_thread_, phase);

                [[maybe_unused]] hpx::tracing::background_work_region bg_zone(
                    num_thread_);
                call_and_create_background_thread(thread_, next_thrd,
                    scheduler_, num_thread_, exec_time_, context_storage,
                    callbacks_, running_, idle_loop_count_);
            }
        }

        // Hands the polling role on if this worker holds it (see
        // scheduler_base::release_polling_role): called when the worker starts
        // a busy step and when it leaves its scheduling loop. Only a worker
        // that does background work can hold it.
        void release_polling_role() const noexcept
        {
            if (enabled_)
            {
                scheduler_.release_polling_role(num_thread_);
            }
        }

        // Stops the background thread, if it exists (see
        // stop_background_thread).
        void stop(thread_id_ref_type& next_thrd,
            hpx::execution_base::this_thread::detail::agent_storage*
                context_storage)
        {
            if (thread_ != nullptr)
            {
                stop_background_thread(thread_, next_thrd, scheduler_,
                    num_thread_, exec_time_, context_storage, running_);
            }
        }

        // Leaves a background thread that is in the middle of its work to the
        // scheduler, as a regular thread, and creates a new one. Runs the old
        // one once more first, if its work is done then it only exits.
        void replace(thread_id_ref_type& next_thrd,
            hpx::execution_base::this_thread::detail::agent_storage*
                context_storage)
        {
            stop(next_thrd, context_storage);
            start();
        }

    private:
        threads::policies::scheduler_base& scheduler_;
        std::size_t const num_thread_;
        scheduling_callbacks const& callbacks_;
        background_work_exec_time exec_time_;
        std::int64_t& idle_loop_count_;
        bool const enabled_;

        std::shared_ptr<background_thread_flags> running_;
        thread_id_ref_type thread_;
    };
}    // namespace hpx::threads::detail
