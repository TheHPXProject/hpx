//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_THREAD_POOL_WATCHDOG)

#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/threadmanager.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/runtime_local/runtime_local.hpp>
#include <hpx/runtime_local/thread_pool_helpers.hpp>
#include <hpx/runtime_local/thread_pool_watchdog.hpp>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace hpx::threads {

    namespace {

        using clock = std::chrono::steady_clock;

        // The getters are read with reset == false, so that the watchdog
        // doesn't move the reset points the performance counters use. A total
        // that went down was reset by another reader; the value read is then
        // the best estimate of what is new.
        [[maybe_unused]] std::int64_t delta(
            std::int64_t current, std::int64_t previous) noexcept
        {
            return current >= previous ? current - previous : current;
        }

        // the totals of a worker at the previous sample
        struct worker_totals
        {
            std::int64_t executed = 0;
            std::int64_t stolen_from = 0;
            std::int64_t stolen_to = 0;
            std::int64_t exec_time = -1;
            std::int64_t tfunc_time = -1;
        };

        struct pool_state
        {
            thread_pool_base* pool = nullptr;
            std::vector<worker_totals> previous;
            thread_pool_watchdog_sample sample;

            // Counter names for hpx::tracing, built once so that a sample
            // doesn't allocate. The pool names are queue length, longest
            // queue, executed, stolen and idle rate; the worker names are
            // queue length and idle rate of each worker.
            std::vector<std::string> names;
            std::vector<std::string> worker_names;
        };

        class watchdog
        {
        public:
            watchdog(std::chrono::microseconds interval, int trace_level)
              : interval_(interval)
              , trace_level_(trace_level)
            {
                // This runs on a thread of the runtime; the watchdog's own
                // thread is not registered with it.
                hpx::runtime& rt = hpx::get_runtime();
                topology_ = &rt.get_topology();
                mask_type const used =
                    rt.get_thread_manager().get_used_processing_units();
                if (threads::any(used))
                {
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    affinity_ = topology_->get_service_affinity_mask(used, ec);
                }

                std::size_t const num_pools =
                    hpx::resource::get_num_thread_pools();
                pools_.resize(num_pools);
                for (std::size_t p = 0; p != num_pools; ++p)
                {
                    pool_state& state = pools_[p];
                    state.pool = &hpx::resource::get_thread_pool(p);

                    // the configured workers; get_os_thread_count() drops
                    // when a processing unit is removed
                    std::size_t const num_workers =
                        hpx::resource::get_num_threads(p);
                    state.previous.resize(num_workers);
                    state.sample.pool_name = state.pool->get_pool_name();
                    state.sample.workers.resize(num_workers);
                    if (trace_level_ > 0)
                        create_counters(state);
                }

                // the first sample gives the changes since these totals
                for (auto& state : pools_)
                    read(state);

                snapshot_.reserve(num_pools);
                thread_ = std::thread(&watchdog::run, this);
            }

            watchdog(watchdog const&) = delete;
            watchdog(watchdog&&) = delete;
            watchdog& operator=(watchdog const&) = delete;
            watchdog& operator=(watchdog&&) = delete;

            ~watchdog()
            {
                {
                    std::lock_guard<std::mutex> l(mtx_);
                    stop_ = true;
                }
                cond_.notify_one();
                thread_.join();
            }

            std::vector<thread_pool_watchdog_sample> snapshot()
            {
                std::lock_guard<std::mutex> l(snapshot_mtx_);
                return snapshot_;
            }

            thread_pool_watchdog_statistics statistics()
            {
                std::lock_guard<std::mutex> l(snapshot_mtx_);
                return statistics_;
            }

        private:
            void create_counters(pool_state& state)
            {
                std::string const prefix =
                    "watchdog/" + state.sample.pool_name + "/";
                for (char const* name : {"queue length", "max queue length",
                         "executed threads", "stolen threads", "idle rate"})
                {
                    state.names.push_back(prefix + name);
                }
                if (trace_level_ > 1)
                {
                    for (std::size_t i = 0; i != state.sample.workers.size();
                        ++i)
                    {
                        std::string const worker =
                            prefix + "worker#" + std::to_string(i) + "/";
                        state.worker_names.push_back(worker + "queue length");
                        state.worker_names.push_back(worker + "idle rate");
                    }
                }
                for (auto const& name : state.names)
                    hpx::tracing::create_counter(name, name);
                for (auto const& name : state.worker_names)
                    hpx::tracing::create_counter(name, name);
            }

            // Read the totals of all workers of the pool and store the changes
            // since the previous read into the pool's sample.
            void read(pool_state& state)
            {
                thread_pool_base& pool = *state.pool;
                thread_pool_watchdog_sample& s = state.sample;
                s.queue_length = 0;
                s.max_queue_length = 0;
#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
                s.executed_threads = 0;
#endif
#if defined(HPX_HAVE_THREAD_STEALING_COUNTS)
                s.stolen = 0;
#endif
                s.idle_rate = -1.0;
                s.idle_rate_workers = 0;
                [[maybe_unused]] double idle_sum = 0.0;

                for (std::size_t i = 0; i != s.workers.size(); ++i)
                {
                    thread_pool_watchdog_worker_sample& w = s.workers[i];
                    [[maybe_unused]] worker_totals& prev = state.previous[i];

                    w.queue_length = pool.get_queue_length(i, false);
                    s.queue_length += w.queue_length;
                    s.max_queue_length =
                        (std::max) (s.max_queue_length, w.queue_length);

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
                    std::int64_t const executed =
                        pool.get_executed_threads(i, false);
                    w.executed_threads = delta(executed, prev.executed);
                    prev.executed = executed;
                    s.executed_threads += w.executed_threads;
#endif
#if defined(HPX_HAVE_THREAD_STEALING_COUNTS)
                    std::int64_t const stolen_from =
                        pool.get_num_stolen_from_pending(i, false) +
                        pool.get_num_stolen_from_staged(i, false);
                    std::int64_t const stolen_to =
                        pool.get_num_stolen_to_pending(i, false) +
                        pool.get_num_stolen_to_staged(i, false);
                    w.stolen_from = delta(stolen_from, prev.stolen_from);
                    w.stolen_to = delta(stolen_to, prev.stolen_to);
                    prev.stolen_from = stolen_from;
                    prev.stolen_to = stolen_to;
                    s.stolen += w.stolen_to;
#endif
#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS) &&                              \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
                    // Both times only move when a thread returns. The two
                    // reads are not atomic together, so the pair can be off by
                    // one thread, which the clamp hides.
                    std::int64_t const exec_time =
                        pool.get_cumulative_thread_duration(i, false);
                    std::int64_t const tfunc_time =
                        pool.get_cumulative_duration(i, false);
                    w.idle_rate = -1.0;
                    if (prev.tfunc_time >= 0 && tfunc_time > prev.tfunc_time &&
                        exec_time >= prev.exec_time)
                    {
                        double const busy =
                            static_cast<double>(exec_time - prev.exec_time) /
                            static_cast<double>(tfunc_time - prev.tfunc_time);
                        w.idle_rate = std::clamp(1.0 - busy, 0.0, 1.0);
                        idle_sum += w.idle_rate;
                        ++s.idle_rate_workers;
                    }
                    prev.exec_time = exec_time;
                    prev.tfunc_time = tfunc_time;
#endif
                }

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS) &&                              \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
                if (s.idle_rate_workers != 0)
                {
                    s.idle_rate =
                        idle_sum / static_cast<double>(s.idle_rate_workers);
                }
#endif
                auto const t = clock::now();
                if (s.timestamp != clock::time_point())
                    s.interval = t - s.timestamp;
                s.timestamp = t;
            }

            void trace(pool_state const& state) const
            {
                thread_pool_watchdog_sample const& s = state.sample;
                double const values[] = {static_cast<double>(s.queue_length),
                    static_cast<double>(s.max_queue_length),
                    static_cast<double>(s.executed_threads),
                    static_cast<double>(s.stolen), s.idle_rate};
                for (std::size_t k = 0; k != state.names.size(); ++k)
                {
                    // a value the build doesn't keep is not plotted
                    if (values[k] >= 0.0)
                    {
                        hpx::tracing::sample_counter(
                            state.names[k], state.names[k], values[k]);
                    }
                }
                for (std::size_t i = 0; 2 * i < state.worker_names.size(); ++i)
                {
                    auto const& w = s.workers[i];
                    hpx::tracing::sample_counter(state.worker_names[2 * i],
                        state.worker_names[2 * i],
                        static_cast<double>(w.queue_length));
                    if (w.idle_rate >= 0.0)
                    {
                        hpx::tracing::sample_counter(
                            state.worker_names[2 * i + 1],
                            state.worker_names[2 * i + 1], w.idle_rate);
                    }
                }
            }

            void sample()
            {
                for (auto& state : pools_)
                {
                    read(state);
                    ++state.sample.sequence;
                    if (trace_level_ > 0)
                        trace(state);
                }

                std::lock_guard<std::mutex> l(snapshot_mtx_);
                snapshot_.resize(pools_.size());
                for (std::size_t p = 0; p != pools_.size(); ++p)
                    snapshot_[p] = pools_[p].sample;
            }

            void run()
            {
                // pthread names are limited to 15 characters
                hpx::util::set_thread_name("pool-watchdog");
                hpx::tracing::register_thread("pool-watchdog");

                // A new thread inherits the affinity of the thread that
                // created it, here a worker bound to one processing unit. Bind
                // it like the runtime's service threads instead.
                if (threads::any(affinity_))
                {
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    topology_->set_thread_affinity_mask(affinity_, ec);
                    if (ec)
                    {
                        LRT_(warning).format("thread pool watchdog: failed to "
                                             "set the thread's affinity: {}",
                            ec.get_message());
                    }
                }

                auto next = clock::now() + interval_;
                std::unique_lock<std::mutex> l(mtx_);
                while (!cond_.wait_until(l, next, [this] { return stop_; }))
                {
                    l.unlock();

                    auto const start = clock::now();
                    sample();
                    auto const end = clock::now();

                    // keep the period, but don't catch up on missed samples
                    next += interval_;
                    bool const late = next <= end;
                    if (late)
                        next = end + interval_;

                    // under the snapshot's mutex, so that a reader gets
                    // statistics that fit together
                    auto const time =
                        std::chrono::duration_cast<std::chrono::nanoseconds>(
                            end - start);
                    {
                        std::lock_guard<std::mutex> sl(snapshot_mtx_);
                        ++statistics_.samples;
                        statistics_.total_time += time;
                        statistics_.max_time =
                            (std::max) (statistics_.max_time, time);
                        if (late)
                            ++statistics_.late_samples;
                    }

                    l.lock();
                }
            }

            clock::duration const interval_;
            int const trace_level_;
            threads::topology const* topology_ = nullptr;
            mask_type affinity_ = mask_type();
            std::vector<pool_state> pools_;

            std::mutex mtx_;
            std::condition_variable cond_;
            bool stop_ = false;

            std::mutex snapshot_mtx_;
            std::vector<thread_pool_watchdog_sample> snapshot_;
            thread_pool_watchdog_statistics statistics_;

            std::thread thread_;
        };

        // The objects below are never destroyed: ~runtime stops the watchdog
        // and may run during the destruction of static objects.

        // Guards the_watchdog(). It is held while the watchdog is created, so
        // that start can't race with the runtime's stop, but not while the
        // watchdog's thread is joined.
        std::mutex& watchdog_mutex()
        {
            static std::mutex* const mtx = new std::mutex;
            return *mtx;
        }

        // Held by stop until the watchdog's thread is joined, so that a second
        // caller (the runtime) doesn't return while the first still joins.
        std::mutex& stop_mutex()
        {
            static std::mutex* const mtx = new std::mutex;
            return *mtx;
        }

        std::unique_ptr<watchdog>& the_watchdog()
        {
            static auto* const w = new std::unique_ptr<watchdog>;
            return *w;
        }
    }    // namespace

    bool start_thread_pool_watchdog(std::chrono::microseconds interval,
        int trace_level, hpx::error_code& ec)
    {
        // the upper bound keeps the deadlines far from overflowing
        if (interval.count() <= 0 || interval > std::chrono::hours(1))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::threads::start_thread_pool_watchdog",
                "the interval must be positive and at most one hour ({} us "
                "given)",
                interval.count());
            return false;
        }

        std::lock_guard<std::mutex> l(watchdog_mutex());

        // runtime::stopping sets the state to stopped before it stops the
        // watchdog, so a start can't slip in after that stop. ~runtime stops
        // the watchdog without changing the state, for the paths that skip
        // stopping().
        hpx::runtime const* rt = hpx::get_runtime_ptr();
        if (rt == nullptr || rt->get_state() != hpx::state::running)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::threads::start_thread_pool_watchdog",
                "the runtime is not running");
            return false;
        }

        if (&ec != &hpx::throws)
            ec = hpx::make_success_code();

        if (the_watchdog())
            return false;

        the_watchdog() = std::make_unique<watchdog>(interval, trace_level);
        return true;
    }

    void stop_thread_pool_watchdog() noexcept
    {
        std::lock_guard<std::mutex> stop_lock(stop_mutex());

        std::unique_ptr<watchdog> w;
        {
            std::lock_guard<std::mutex> l(watchdog_mutex());
            w = HPX_MOVE(the_watchdog());
        }

        // joins the watchdog's thread outside of watchdog_mutex, so that
        // readers of the snapshot don't wait for it
        w.reset();
    }

    bool is_thread_pool_watchdog_running()
    {
        std::lock_guard<std::mutex> l(watchdog_mutex());
        return the_watchdog() != nullptr;
    }

    std::vector<thread_pool_watchdog_sample> get_thread_pool_watchdog_snapshot()
    {
        std::lock_guard<std::mutex> l(watchdog_mutex());
        if (!the_watchdog())
            return {};
        return the_watchdog()->snapshot();
    }

    thread_pool_watchdog_statistics get_thread_pool_watchdog_statistics()
    {
        std::lock_guard<std::mutex> l(watchdog_mutex());
        if (!the_watchdog())
            return {};
        return the_watchdog()->statistics();
    }
}    // namespace hpx::threads

#endif
