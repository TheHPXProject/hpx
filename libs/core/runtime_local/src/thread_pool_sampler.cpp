//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/threadmanager.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/runtime_local/runtime_local.hpp>
#include <hpx/runtime_local/thread_pool_helpers.hpp>
#include <hpx/runtime_local/thread_pool_sampler.hpp>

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

        // The getters are read with reset == false, so that the sampler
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
            thread_pool_sampler_sample sample;

            // Counter names for hpx::tracing, built once so that a sample
            // doesn't allocate. The pool names are queue length, longest
            // queue, executed, stolen and idle rate; the worker names are
            // queue length and idle rate of each worker.
            std::vector<std::string> names;
            std::vector<std::string> worker_names;
        };

        class sampler
        {
        public:
            sampler(std::chrono::microseconds interval, int trace_level,
                bool paused)
              : interval_(interval)
              , trace_level_(trace_level)
              , paused_(paused)
            {
                // This runs on a thread of the runtime; the sampler's own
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
                thread_ = std::thread(&sampler::run, this);
            }

            sampler(sampler const&) = delete;
            sampler(sampler&&) = delete;
            sampler& operator=(sampler const&) = delete;
            sampler& operator=(sampler&&) = delete;

            ~sampler()
            {
                {
                    std::lock_guard<std::mutex> l(mtx_);
                    stop_ = true;
                }
                cond_.notify_all();
                thread_.join();
            }

            // Pausing also waits for a sample in progress, so that no sample
            // is taken once this returns. The sample doesn't take the
            // runtime's locks, so the wait is short.
            void pause(bool paused)
            {
                std::unique_lock<std::mutex> l(mtx_);
                paused_ = paused;
                cond_.notify_all();
                if (paused)
                    cond_.wait(l, [this] { return !sampling_; });
            }

            std::vector<thread_pool_sampler_sample> snapshot()
            {
                std::lock_guard<std::mutex> l(snapshot_mtx_);
                return snapshot_;
            }

            thread_pool_sampler_statistics statistics()
            {
                std::lock_guard<std::mutex> l(snapshot_mtx_);
                return statistics_;
            }

        private:
            void create_counters(pool_state& state)
            {
                std::string const prefix =
                    "sampler/" + state.sample.pool_name + "/";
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
                thread_pool_sampler_sample& s = state.sample;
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
                    thread_pool_sampler_worker_sample& w = s.workers[i];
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
                thread_pool_sampler_sample const& s = state.sample;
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
                hpx::util::set_thread_name("pool-sampler");
                hpx::tracing::register_thread("pool-sampler");

                // A new thread inherits the affinity of the thread that
                // created it, here a worker bound to one processing unit. Bind
                // it like the runtime's service threads instead.
                if (threads::any(affinity_))
                {
                    hpx::error_code ec(hpx::throwmode::lightweight);
                    topology_->set_thread_affinity_mask(affinity_, ec);
                    if (ec)
                    {
                        LRT_(warning).format("thread pool sampler: failed to "
                                             "set the thread's affinity: {}",
                            ec.get_message());
                    }
                }

                auto next = clock::now() + interval_;
                std::unique_lock<std::mutex> l(mtx_);
                for (;;)
                {
                    // While the runtime is suspended, wait without a timeout
                    // until it resumes, and start a new period after that.
                    if (paused_)
                    {
                        cond_.wait(l, [this] { return stop_ || !paused_; });
                        next = clock::now() + interval_;
                    }
                    if (stop_)
                        break;
                    if (cond_.wait_until(
                            l, next, [this] { return stop_ || paused_; }))
                    {
                        continue;
                    }

                    sampling_ = true;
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
                    sampling_ = false;
                    cond_.notify_all();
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
            bool paused_;
            bool sampling_ = false;

            std::mutex snapshot_mtx_;
            std::vector<thread_pool_sampler_sample> snapshot_;
            thread_pool_sampler_statistics statistics_;

            std::thread thread_;
        };

        // The objects below are never destroyed: ~runtime stops the sampler
        // and may run during the destruction of static objects.

        // Guards the_sampler(). It is held while the sampler is created, so
        // that start can't race with the runtime's stop, but not while the
        // sampler's thread is joined.
        std::mutex& sampler_mutex()
        {
            static std::mutex* const mtx = new std::mutex;
            return *mtx;
        }

        // Held by stop until the sampler's thread is joined, so that a second
        // caller (the runtime) doesn't return while the first still joins.
        std::mutex& stop_mutex()
        {
            static std::mutex* const mtx = new std::mutex;
            return *mtx;
        }

        std::unique_ptr<sampler>& the_sampler()
        {
            static auto* const w = new std::unique_ptr<sampler>;
            return *w;
        }

        // Whether the runtime is suspended, guarded by sampler_mutex(). A
        // sampler started while the runtime suspends or resumes starts paused
        // until the runtime has resumed.
        bool& sampler_paused()
        {
            static bool paused = false;
            return paused;
        }
    }    // namespace

    bool start_thread_pool_sampler(std::chrono::microseconds interval,
        int trace_level, hpx::error_code& ec)
    {
        // the upper bound keeps the deadlines far from overflowing
        if (interval.count() <= 0 || interval > std::chrono::hours(1))
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "hpx::threads::start_thread_pool_sampler",
                "the interval must be positive and at most one hour ({} us "
                "given)",
                interval.count());
            return false;
        }

        std::lock_guard<std::mutex> l(sampler_mutex());

        // runtime::stopping sets the state to stopped before it stops the
        // sampler, so a start can't slip in after that stop. ~runtime stops
        // the sampler without changing the state, for the paths that skip
        // stopping().
        hpx::runtime const* rt = hpx::get_runtime_ptr();
        if (rt == nullptr || rt->get_state() != hpx::state::running)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "hpx::threads::start_thread_pool_sampler",
                "the runtime is not running");
            return false;
        }

        if (&ec != &hpx::throws)
            ec = hpx::make_success_code();

        if (the_sampler())
            return false;

        the_sampler() =
            std::make_unique<sampler>(interval, trace_level, sampler_paused());
        return true;
    }

    namespace detail {

        void set_thread_pool_sampler_paused(bool paused) noexcept
        {
            std::lock_guard<std::mutex> l(sampler_mutex());
            sampler_paused() = paused;
            if (the_sampler())
                the_sampler()->pause(paused);
        }
    }    // namespace detail

    void stop_thread_pool_sampler() noexcept
    {
        std::lock_guard<std::mutex> stop_lock(stop_mutex());

        std::unique_ptr<sampler> w;
        {
            std::lock_guard<std::mutex> l(sampler_mutex());
            w = HPX_MOVE(the_sampler());
        }

        // joins the sampler's thread outside of sampler_mutex, so that
        // readers of the snapshot don't wait for it
        w.reset();
    }

    bool is_thread_pool_sampler_running()
    {
        std::lock_guard<std::mutex> l(sampler_mutex());
        return the_sampler() != nullptr;
    }

    std::vector<thread_pool_sampler_sample> get_thread_pool_sampler_snapshot()
    {
        std::lock_guard<std::mutex> l(sampler_mutex());
        if (!the_sampler())
            return {};
        return the_sampler()->snapshot();
    }

    thread_pool_sampler_statistics get_thread_pool_sampler_statistics()
    {
        std::lock_guard<std::mutex> l(sampler_mutex());
        if (!the_sampler())
            return {};
        return the_sampler()->statistics();
    }
}    // namespace hpx::threads
