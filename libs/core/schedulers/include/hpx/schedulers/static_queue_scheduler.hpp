//  Copyright (c) 2007-2023 Hartmut Kaiser
//  Copyright (c) 2011      Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/schedulers/deadlock_detection.hpp>
#include <hpx/schedulers/local_queue_scheduler.hpp>
#include <hpx/schedulers/lockfree_queue_backends.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <mutex>
#include <string_view>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::threads::policies {

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_CXX11_STD_ATOMIC_128BIT)
    HPX_CXX_CORE_EXPORT using default_static_queue_scheduler_terminated_queue =
        lockfree_lifo;
#else
    HPX_CXX_CORE_EXPORT using default_static_queue_scheduler_terminated_queue =
        lockfree_fifo;
#endif

    ///////////////////////////////////////////////////////////////////////////
    /// The local_queue_scheduler maintains exactly one queue of work
    /// items (threads) per OS thread, where this OS thread pulls its next work
    /// from.
    HPX_CXX_CORE_EXPORT template <typename Mutex = std::mutex,
        typename PendingQueuing = lockfree_fifo,
        typename StagedQueuing = concurrentqueue_fifo,
        typename TerminatedQueuing =
            default_static_queue_scheduler_terminated_queue>
    class static_queue_scheduler final
      : public local_queue_scheduler<Mutex, PendingQueuing, StagedQueuing,
            TerminatedQueuing>
    {
    public:
        using base_type = local_queue_scheduler<Mutex, PendingQueuing,
            StagedQueuing, TerminatedQueuing>;

        explicit static_queue_scheduler(
            typename base_type::init_parameter_type const& init,
            bool deferred_initialization = true)
          : base_type(init, deferred_initialization)
        {
        }

        static std::string_view get_scheduler_name()
        {
            return "static_queue_scheduler";
        }

        scheduler_mode adjust_scheduler_mode(
            scheduler_mode mode) noexcept override
        {
            // this scheduler does not support stealing or numa stealing
            mode = static_cast<scheduler_mode>(
                mode & ~scheduler_mode::enable_stealing);
            return static_cast<scheduler_mode>(
                mode & ~scheduler_mode::enable_stealing_numa);
        }

        // This scheduler never takes work from the queue of another worker. A
        // worker that is exiting leaves its scheduling loop once its own
        // queue is empty, so work posted to it afterwards would never run.
        // Post such work to the calling worker instead: it is still in its
        // loop (it runs the calling HPX thread) and runs its own queue before
        // it leaves.
        void create_thread(thread_init_data& data, thread_id_ref_type* id,
            error_code& ec) override
        {
            data.schedulehint = redirect_if_exiting(data.schedulehint);
            base_type::create_thread(data, id, ec);
        }

        void schedule_thread(threads::thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint, bool allow_fallback,
            thread_priority priority = thread_priority::default_) override
        {
            base_type::schedule_thread(HPX_MOVE(thrd),
                redirect_if_exiting(schedulehint), allow_fallback, priority);
        }

        void schedule_thread_last(threads::thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint, bool allow_fallback,
            thread_priority priority = thread_priority::default_) override
        {
            base_type::schedule_thread_last(HPX_MOVE(thrd),
                redirect_if_exiting(schedulehint), allow_fallback, priority);
        }

        // Return the next thread to be executed, return false if none is
        // available
        bool get_next_thread(std::size_t num_thread, bool,
            threads::thread_id_ref_type& thrd, bool /*enable_stealing*/)
        {
            using thread_queue_type = typename base_type::thread_queue_type;

            {
                HPX_ASSERT(num_thread < this->queues_.size());

                thread_queue_type* q = this->queues_[num_thread];
                bool result = q->get_next_thread(thrd);

                q->increment_num_pending_accesses();
                if (result)
                    return true;
                q->increment_num_pending_misses();
            }

            return false;
        }

        // This is a function which gets called periodically by the thread
        // manager to allow for maintenance tasks to be executed in the
        // scheduler. Returns true if the OS thread calling this function has to
        // be terminated (i.e. no more work has to be done).
        bool wait_or_add_new(std::size_t num_thread, bool running,
            [[maybe_unused]] std::int64_t& idle_loop_count, bool,
            std::size_t& added, thread_id_ref_type* = nullptr)
        {
            HPX_ASSERT(num_thread < this->queues_.size());

            added = 0;

            bool result = true;

            result =
                this->queues_[num_thread]->wait_or_add_new(running, added) &&
                result;
            if (0 != added)
                return result;

            // Check if we have been disabled
            if (!running)
            {
                return true;
            }

#ifdef HPX_HAVE_THREAD_MINIMAL_DEADLOCK_DETECTION
            // no new work is available, are we deadlocked?
            if (HPX_UNLIKELY(get_minimal_deadlock_detection_enabled() &&
                    LHPX_ENABLED(error)))
            {
                bool suspended_only = true;

                for (std::size_t i = 0;
                    suspended_only && i != this->queues_.size(); ++i)
                {
                    suspended_only = this->queues_[i]->dump_suspended_threads(
                        i, idle_loop_count, running);
                }

                if (HPX_UNLIKELY(suspended_only))
                {
                    LTM_(warning).format(
                        "queue({}): no new work available, are we deadlocked?",
                        num_thread);
                }
            }
#endif

            return result;
        }

    private:
        // see create_thread
        threads::thread_schedule_hint redirect_if_exiting(
            threads::thread_schedule_hint schedulehint)
        {
            // only a worker of this pool can take the work
            auto const* pool = this->get_parent_pool();
            if (pool == nullptr ||
                threads::detail::get_thread_pool_num_tss() !=
                    pool->get_pool_index())
            {
                return schedulehint;
            }

            std::size_t const self =
                threads::detail::get_local_thread_num_tss();
            std::size_t const queue_size = this->queues_.size();
            if (self >= queue_size)
                return schedulehint;

            // pick the target the way local_queue_scheduler does, so that a
            // round-robin choice is checked as well
            std::size_t target =
                schedulehint.mode() == thread_schedule_hint_mode::thread ?
                static_cast<std::size_t>(schedulehint.hint) :
                static_cast<std::size_t>(-1);
            if (target == static_cast<std::size_t>(-1))
                target = this->curr_queue_++ % queue_size;
            else
                target %= queue_size;

            if (target != self &&
                this->get_state(target).load(std::memory_order_relaxed) >=
                    hpx::state::stopping)
            {
                target = self;
            }
            schedulehint.mode(thread_schedule_hint_mode::thread);
            schedulehint.hint = static_cast<std::int16_t>(target);
            return schedulehint;
        }
    };
}    // namespace hpx::threads::policies
