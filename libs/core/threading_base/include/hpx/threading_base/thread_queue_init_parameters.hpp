//  Copyright (c) 2019 Mikael Simberg
//  Copyright (c) 2023-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <limits>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx::threads::policies {

    /// Which workers of a scheduler may poll the network in their background
    /// work (hpx.polling_workers, see scheduler_base::may_poll_network).
    HPX_CXX_CORE_EXPORT enum class polling_workers : std::uint8_t {
        /// every worker that does background work (the default)
        all = 0,

        /// the first workers of the pool, as many as given to
        /// scheduler_base::set_polling_workers
        fixed = 1,

        /// by load: up to k idle workers (as many as given to
        /// scheduler_base::set_polling_workers, 1 by default) hold the
        /// polling role, each keeps it until its next busy step of
        /// background work (every max_busy_loop_count + 1 threads it runs) or
        /// until it goes to sleep, and a busy worker polls while fewer than k
        /// workers hold it
        load = 2
    };

    HPX_CXX_CORE_EXPORT struct thread_queue_init_parameters
    {
        explicit thread_queue_init_parameters(
            std::int64_t max_thread_count = static_cast<std::int64_t>(
                HPX_THREAD_QUEUE_MAX_THREAD_COUNT),
            std::int64_t min_tasks_to_steal_pending = static_cast<std::int64_t>(
                HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_PENDING),
            std::int64_t min_tasks_to_steal_staged = static_cast<std::int64_t>(
                HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_STAGED),
            std::int64_t min_add_new_count = static_cast<std::int64_t>(
                HPX_THREAD_QUEUE_MIN_ADD_NEW_COUNT),
            std::int64_t max_add_new_count = static_cast<std::int64_t>(
                HPX_THREAD_QUEUE_MAX_ADD_NEW_COUNT),
            std::int64_t min_delete_count = static_cast<std::int64_t>(
                HPX_THREAD_QUEUE_MIN_DELETE_COUNT),
            std::int64_t max_delete_count = static_cast<std::int64_t>(
                HPX_THREAD_QUEUE_MAX_DELETE_COUNT),
            std::int64_t max_terminated_threads = static_cast<std::int64_t>(
                HPX_THREAD_QUEUE_MAX_TERMINATED_THREADS),
            std::size_t init_threads_count = static_cast<std::size_t>(
                HPX_THREAD_QUEUE_INIT_THREADS_COUNT),
            std::size_t cached_threads_count = static_cast<std::size_t>(
                HPX_THREAD_QUEUE_CACHED_THREADS_COUNT),
            double max_idle_backoff_time = static_cast<double>(
                HPX_IDLE_BACKOFF_TIME_MAX),
            std::ptrdiff_t small_stacksize = HPX_SMALL_STACK_SIZE,
            std::ptrdiff_t medium_stacksize = HPX_MEDIUM_STACK_SIZE,
            std::ptrdiff_t large_stacksize = HPX_LARGE_STACK_SIZE,
            std::ptrdiff_t huge_stacksize = HPX_HUGE_STACK_SIZE,
            std::int64_t min_tasks_to_steal_staged_early =
                static_cast<std::int64_t>(
                    HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_STAGED_EARLY),
            std::int64_t idle_loop_count_steal_staged =
                static_cast<std::int64_t>(HPX_IDLE_LOOP_COUNT_STEAL_STAGED),
            std::int64_t min_tasks_to_steal_pending_early =
                static_cast<std::int64_t>(
                    HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_PENDING_EARLY),
            double min_idle_backoff_time = static_cast<double>(
                HPX_IDLE_BACKOFF_TIME_MIN),
            double idle_backoff_steal_check_interval = static_cast<double>(
                HPX_IDLE_BACKOFF_STEAL_CHECK_INTERVAL)) noexcept
          : max_thread_count_(max_thread_count)
          , min_tasks_to_steal_pending_(min_tasks_to_steal_pending)
          , min_tasks_to_steal_staged_(min_tasks_to_steal_staged)
          , min_add_new_count_(min_add_new_count < max_add_new_count ?
                    min_add_new_count :
                    max_add_new_count)
          , max_add_new_count_(max_add_new_count)
          , min_delete_count_(min_delete_count < max_delete_count ?
                    min_delete_count :
                    max_delete_count)
          , max_delete_count_(max_delete_count)
          , max_terminated_threads_(max_terminated_threads)
          , init_threads_count_(init_threads_count)
          , cached_threads_count_(cached_threads_count)
          , max_idle_backoff_time_(max_idle_backoff_time)
          , small_stacksize_(small_stacksize)
          , medium_stacksize_(medium_stacksize)
          , large_stacksize_(large_stacksize)
          , huge_stacksize_(huge_stacksize)
          , nostack_stacksize_((std::numeric_limits<std::ptrdiff_t>::max)())
          , min_tasks_to_steal_staged_early_(min_tasks_to_steal_staged_early)
          , idle_loop_count_steal_staged_(idle_loop_count_steal_staged)
          , min_tasks_to_steal_pending_early_(min_tasks_to_steal_pending_early)
          , min_idle_backoff_time_(min_idle_backoff_time)
          , idle_backoff_steal_check_interval_(
                (std::max) (idle_backoff_steal_check_interval, 0.0))
        {
        }

        std::int64_t max_thread_count_;
        std::int64_t min_tasks_to_steal_pending_;
        std::int64_t min_tasks_to_steal_staged_;
        std::int64_t min_add_new_count_;
        std::int64_t max_add_new_count_;
        std::int64_t min_delete_count_;
        std::int64_t max_delete_count_;
        std::int64_t max_terminated_threads_;
        std::size_t init_threads_count_;
        std::size_t cached_threads_count_;
        double max_idle_backoff_time_;
        std::ptrdiff_t const small_stacksize_;
        std::ptrdiff_t const medium_stacksize_;
        std::ptrdiff_t const large_stacksize_;
        std::ptrdiff_t const huge_stacksize_;
        std::ptrdiff_t const nostack_stacksize_;

        // used by the local priority queue scheduler: staged tasks are stolen
        // after idle_loop_count_steal_staged_ empty scheduling loop iterations
        // already, but only from queues holding at least
        // min_tasks_to_steal_staged_early_ of them, unless the thieves found
        // a victim's queue short but not empty often enough in a row (see
        // HPX_IDLE_LOOP_COUNT_STEAL_STAGED and
        // HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_STAGED_EARLY)
        std::int64_t min_tasks_to_steal_staged_early_;
        std::int64_t idle_loop_count_steal_staged_;

        // used by the local priority queue scheduler: a worker steals pending
        // tasks only from queues holding at least
        // min_tasks_to_steal_pending_early_ of them, unless it found a
        // victim's queue short but not empty often enough in a row (see
        // HPX_THREAD_QUEUE_MIN_TASKS_TO_STEAL_PENDING_EARLY)
        std::int64_t min_tasks_to_steal_pending_early_;

        // idle backoff periods (us) shorter than this are spent spinning
        // instead of sleeping (see HPX_IDLE_BACKOFF_TIME_MIN)
        double min_idle_backoff_time_;

        // a spinning idle worker looks at the queues it steals from every
        // this many microseconds (see HPX_IDLE_BACKOFF_STEAL_CHECK_INTERVAL)
        double idle_backoff_steal_check_interval_;

        // the workers that may poll the network (hpx.polling_workers), and
        // their number (polling_workers::fixed) or the number of holders of
        // the polling role (polling_workers::load), see
        // scheduler_base::set_polling_workers
        std::size_t polling_count_ = 0;

        // the number of workers of the pool that do background work (the
        // first ones, hpx.max_background_threads at most): only these poll
        // the network or hold the polling role
        std::size_t background_workers_ =
            (std::numeric_limits<std::size_t>::max)();

        // the spin rounds of an idle worker that is refused the polling role
        // (hpx.polling_refused_rounds), see
        // detail::polling_role::set_refused_rounds
        std::uint32_t polling_refused_rounds_ = 4;

        polling_workers polling_workers_ = polling_workers::all;
    };
}    // namespace hpx::threads::policies
