//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/threading_base/thread_pool_base.hpp>
#include <hpx/threading_base/thread_pool_statistics.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace hpx::threads {

    thread_pool_statistics::thread_pool_statistics(
        thread_pool_base& pool, std::size_t num_workers)
      : pool_(&pool)
      , previous_(num_workers)
      , idle_rates_(num_workers)
      , workers_(num_workers)
    {
        for (std::size_t i = 0; i != num_workers; ++i)
            previous_[i] = read(i);
    }

    thread_pool_statistics::totals thread_pool_statistics::read(
        [[maybe_unused]] std::size_t num) const
    {
        totals t;

        // before the times, so that a worker seen idle has its last thread
        // phase in them (see idle_rate_tracker)
        t.running = pool_->is_worker_active(num);
#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
        t.executed_threads = pool_->get_executed_threads(num, false);
#if defined(HPX_HAVE_THREAD_IDLE_RATES)
        // the two reads are not atomic together, so a phase that ends in
        // between can be in one of them only; idle_rate_tracker clamps that
        t.exec_time = pool_->get_cumulative_thread_duration(num, false);
        t.tfunc_time = pool_->get_cumulative_duration(num, false);
#endif
#endif
#if defined(HPX_HAVE_THREAD_STEALING_COUNTS)
        t.stolen_from = pool_->get_num_stolen_from_pending(num, false) +
            pool_->get_num_stolen_from_staged(num, false);
        t.stolen_to = pool_->get_num_stolen_to_pending(num, false) +
            pool_->get_num_stolen_to_staged(num, false);
#endif
        return t;
    }

    void thread_pool_statistics::update()
    {
        total_ = thread_pool_worker_statistics{};
        max_queue_length_ = 0;
        bool any_running = false;

        for (std::size_t i = 0; i != workers_.size(); ++i)
        {
            thread_pool_worker_statistics& w = workers_[i];
            totals& prev = previous_[i];
            totals const current = read(i);

            w.queue_length = pool_->get_queue_length(i, false);
            w.executed_threads =
                total_delta(current.executed_threads, prev.executed_threads);
            w.stolen_from = total_delta(current.stolen_from, prev.stolen_from);
            w.stolen_to = total_delta(current.stolen_to, prev.stolen_to);
            w.exec_time = total_delta(current.exec_time, prev.exec_time);
            w.tfunc_time = total_delta(current.tfunc_time, prev.tfunc_time);
            w.idle_rate = idle_rates_[i].update(
                w.exec_time, w.tfunc_time, current.running);
            any_running = any_running || current.running;
            prev = current;

            total_.queue_length += w.queue_length;
            total_.executed_threads += w.executed_threads;
            total_.stolen_from += w.stolen_from;
            total_.stolen_to += w.stolen_to;
            total_.exec_time += w.exec_time;
            total_.tfunc_time += w.tfunc_time;
            max_queue_length_ = (std::max) (max_queue_length_, w.queue_length);
        }

        // the ratio of the summed times, like /threads/idle-rate of a pool
        total_.idle_rate = pool_idle_rate_.update(
            total_.exec_time, total_.tfunc_time, any_running);
    }
}    // namespace hpx::threads
