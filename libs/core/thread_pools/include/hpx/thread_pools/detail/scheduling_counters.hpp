//  Copyright (c) 2023 Hartmut Kaiser
//  Copyright (c) 2026 Janay Bhanushali
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstddef>
#include <cstdint>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif

namespace hpx::threads::detail {

    ///////////////////////////////////////////////////////////////////////////
    // A counter only the worker's own OS thread writes, while other threads
    // may read it. A relaxed load and store is enough for a single writer and
    // costs the same as the plain increment it replaces.
    HPX_CXX_CORE_EXPORT class single_writer_counter
    {
    public:
        [[nodiscard]] std::int64_t load() const noexcept
        {
            return value_.load(std::memory_order_relaxed);
        }

        void store(std::int64_t const value) noexcept
        {
            value_.store(value, std::memory_order_relaxed);
        }

        void add(std::int64_t const n) noexcept
        {
            store(load() + n);
        }

    private:
        std::atomic<std::int64_t> value_{0};
    };

    ///////////////////////////////////////////////////////////////////////////
    // The runs of fast idle rounds a worker measured, behind a seqlock so that
    // a reader gets the three values of one moment. Only the worker adds runs.
    HPX_CXX_CORE_EXPORT class fast_idle_counters
    {
    public:
        void add_run(std::int64_t const rounds, std::int64_t const ns) noexcept
        {
            std::uint64_t const seq = seq_.load(std::memory_order_relaxed);
            seq_.store(seq + 1, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);

            runs_.add(1);
            rounds_.add(rounds);
            run_time_.add(ns);

            seq_.store(seq + 2, std::memory_order_release);
        }

        [[nodiscard]] fast_idle_runs snapshot() const noexcept
        {
            while (true)
            {
                std::uint64_t const before =
                    seq_.load(std::memory_order_acquire);
                if ((before & 1) == 0)
                {
                    fast_idle_runs const result{
                        runs_.load(), rounds_.load(), run_time_.load()};
                    std::atomic_thread_fence(std::memory_order_acquire);
                    if (seq_.load(std::memory_order_relaxed) == before)
                    {
                        return result;
                    }
                }
                HPX_SMT_PAUSE;
            }
        }

    private:
        std::atomic<std::uint64_t> seq_{0};
        single_writer_counter runs_;
        single_writer_counter rounds_;
        single_writer_counter run_time_;
    };

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
    HPX_CXX_CORE_EXPORT struct scheduling_counters
    {
        scheduling_counters(single_writer_counter& executed_threads,
            single_writer_counter& executed_thread_phases,
            single_writer_counter& tfunc_time, single_writer_counter& exec_time,
            single_writer_counter& idle_loop_count,
            single_writer_counter& busy_loop_count,
            std::atomic<bool>& is_active,
            std::int64_t& background_work_duration,
            std::int64_t& background_send_duration,
            std::int64_t& background_receive_duration) noexcept
          : executed_threads_(executed_threads)
          , executed_thread_phases_(executed_thread_phases)
          , tfunc_time_(tfunc_time)
          , exec_time_(exec_time)
          , idle_loop_count_(idle_loop_count)
          , busy_loop_count_(busy_loop_count)
          , background_work_duration_(background_work_duration)
          , background_send_duration_(background_send_duration)
          , background_receive_duration_(background_receive_duration)
          , is_active_(is_active)
        {
        }

        single_writer_counter& executed_threads_;
        single_writer_counter& executed_thread_phases_;
        single_writer_counter& tfunc_time_;
        single_writer_counter& exec_time_;
        single_writer_counter& idle_loop_count_;
        single_writer_counter& busy_loop_count_;
        std::int64_t& background_work_duration_;
        std::int64_t& background_send_duration_;
        std::int64_t& background_receive_duration_;
        std::atomic<bool>& is_active_;
    };
#else
    HPX_CXX_CORE_EXPORT struct scheduling_counters
    {
        scheduling_counters(single_writer_counter& executed_threads,
            single_writer_counter& executed_thread_phases,
            single_writer_counter& tfunc_time, single_writer_counter& exec_time,
            single_writer_counter& idle_loop_count,
            single_writer_counter& busy_loop_count,
            std::atomic<bool>& is_active) noexcept
          : executed_threads_(executed_threads)
          , executed_thread_phases_(executed_thread_phases)
          , tfunc_time_(tfunc_time)
          , exec_time_(exec_time)
          , idle_loop_count_(idle_loop_count)
          , busy_loop_count_(busy_loop_count)
          , is_active_(is_active)
        {
        }

        single_writer_counter& executed_threads_;
        single_writer_counter& executed_thread_phases_;
        single_writer_counter& tfunc_time_;
        single_writer_counter& exec_time_;
        single_writer_counter& idle_loop_count_;
        single_writer_counter& busy_loop_count_;
        std::atomic<bool>& is_active_;
    };
#endif    // HPX_HAVE_BACKGROUND_THREAD_COUNTERS
}    // namespace hpx::threads::detail
