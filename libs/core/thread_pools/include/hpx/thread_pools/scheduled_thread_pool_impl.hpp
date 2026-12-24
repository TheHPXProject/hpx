//  Copyright (c) 2017 Shoshana Jakobovits
//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/assert.hpp>
#include <hpx/modules/affinity.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/schedulers.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>

#include <hpx/thread_pools/scheduled_thread_pool.hpp>
#include <hpx/thread_pools/scheduling_loop.hpp>

#include <hpx/config.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#ifdef HPX_HAVE_MAX_CPU_COUNT
#include <bitset>
#endif
#include <exception>
#include <functional>
#include <iosfwd>
#include <latch>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>
#endif

namespace hpx::threads::detail {

    ///////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    struct init_tss_helper
    {
        init_tss_helper(scheduled_thread_pool<Scheduler>& pool,
            std::size_t local_thread_num,
            std::size_t global_thread_num) noexcept
          : pool_(pool)
          , local_thread_num_(local_thread_num)
          , global_thread_num_(global_thread_num)
        {
            pool.notifier_.on_start_thread(local_thread_num_,
                global_thread_num_, pool_.get_pool_id().name().c_str(), "");
            pool.sched_->Scheduler::on_start_thread(local_thread_num_);
        }

        ~init_tss_helper()
        {
            pool_.sched_->Scheduler::on_stop_thread(local_thread_num_);
            pool_.notifier_.on_stop_thread(local_thread_num_,
                global_thread_num_, pool_.get_pool_id().name().c_str(), "");
        }

        scheduled_thread_pool<Scheduler>& pool_;
        std::size_t local_thread_num_;
        std::size_t global_thread_num_;
    };

    ///////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    scheduled_thread_pool<Scheduler>::scheduled_thread_pool(
        std::unique_ptr<Scheduler> sched,
        thread_pool_init_parameters const& init)
      : thread_pool_base(init)
      , sched_(HPX_MOVE(sched))
      , thread_count_(0)
      , tasks_scheduled_(0)
      , network_background_callback_(init.network_background_callback_)
      , max_background_threads_(init.max_background_threads_)
      , max_idle_loop_count_(init.max_idle_loop_count_)
      , max_busy_loop_count_(init.max_busy_loop_count_)
      , shutdown_check_count_(init.shutdown_check_count_)
      , fast_idle_cap_time_(init.fast_idle_cap_time_)
    {
        sched_->set_parent_pool(this);
        sched_->set_max_idle_loop_count(max_idle_loop_count_);
        sched_->set_fast_idle_cap_time(fast_idle_cap_time_);
    }

    template <typename Scheduler>
    scheduled_thread_pool<Scheduler>::~scheduled_thread_pool()
    {
        if (!threads_.empty())
        {
            if (!sched_->Scheduler::has_reached_state(hpx::state::suspended))
            {
                // still running
                std::mutex mtx;
                std::unique_lock<std::mutex> l(mtx);
                stop_locked(l);
            }

            // avoid problems during fatal exceptions handling
            for (auto& t : threads_)
            {
                if (t.joinable())
                    t.join();
            }
            threads_.clear();
        }
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::print_pool(std::ostream& os) const
    {
        os << "[pool \"" << id_.name() << "\", #" << id_.index()    //-V128
           << "] with scheduler: " << Scheduler::get_scheduler_name()
           << "\nis running on PUs : \n";
        os << hpx::threads::to_string(get_used_processing_units())
#ifdef HPX_HAVE_MAX_CPU_COUNT
           << " "
           << std::bitset<HPX_HAVE_MAX_CPU_COUNT>(get_used_processing_units())
#endif
           << '\n';
        os << "on numa domains : \n" << get_numa_domain_bitmap() << '\n';
        os << "pool offset : \n"
           << std::dec << static_cast<std::uint64_t>(this->thread_offset_)
           << "\n";
    }

    template <typename Scheduler>
    bool scheduled_thread_pool<Scheduler>::report_error(
        std::size_t global_thread_num, std::exception_ptr const& e)
    {
        sched_->Scheduler::set_all_states_at_least(hpx::state::terminating);
        bool const result =
            this->thread_pool_base::report_error(global_thread_num, e);

        // The scheduler expects the number of the thread in this pool. Errors
        // are reported to all pools (see threadmanager::report_error): the
        // thread may belong to another pool, or may not be a worker thread at
        // all (-1). The difference wraps around for a thread in front of this
        // pool.
        std::size_t const thread_num = global_thread_num - this->thread_offset_;
        if (thread_num < counter_data_.size())
        {
            sched_->Scheduler::on_error(thread_num, e);
        }
        return result;
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    hpx::state scheduled_thread_pool<Scheduler>::get_state() const
    {
        // This function might get called from within background_work inside the
        // os executors
        if (thread_count_ != 0)
        {
            std::size_t const num_thread = detail::get_local_thread_num_tss();

            // Local thread number may be valid, but the thread may not yet be
            // up.
            if (num_thread != static_cast<std::size_t>(-1) &&
                num_thread < static_cast<std::size_t>(thread_count_))
            {
                return get_state(num_thread);
            }
        }
        return sched_->Scheduler::get_minmax_state().second;
    }

    template <typename Scheduler>
    hpx::state scheduled_thread_pool<Scheduler>::get_state(
        std::size_t num_thread) const
    {
        HPX_ASSERT(num_thread != static_cast<std::size_t>(-1));
        return sched_->Scheduler::get_state(num_thread)
            .load(std::memory_order_acquire);
    }

    template <typename Scheduler>
    bool scheduled_thread_pool<Scheduler>::is_busy()
    {
        // After a fatal error (see report_error) all workers leave their
        // scheduling loops without running the threads that are left. Nothing
        // will run those threads any more, so waiting for them would never
        // end.
        if (sched_->Scheduler::get_minmax_state().first >=
            hpx::state::terminating)
        {
            return false;
        }

        // If we are currently on an HPX thread, which runs on the current pool,
        // we ignore it for the purposes of checking if the pool is busy (i.e.
        // this returns true only if there is *other* work left on this pool).
        std::int64_t hpx_thread_offset =
            (threads::get_self_ptr() && this_thread::get_pool() == this) ? 1 :
                                                                           0;
        bool const have_hpx_threads =
            get_thread_count_unknown(static_cast<std::size_t>(-1), false) >
            sched_->Scheduler::get_background_thread_count() +
                hpx_thread_offset;
        bool const have_polling_work =
            sched_->Scheduler::get_polling_work_count() > 0;

        return have_hpx_threads || have_polling_work;
    }

    template <typename Scheduler>
    bool scheduled_thread_pool<Scheduler>::is_idle()
    {
        return !is_busy();
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::wait(std::unique_lock<std::mutex>& l)
    {
        hpx::unlock_guard<std::unique_lock<std::mutex>> ul(l);
        hpx::util::detail::yield_while_count(
            [&]() {
                std::unique_lock<std::mutex> lk(*l.mutex());
                return is_busy();
            },
            shutdown_check_count_);
    }

    template <typename Scheduler>
    template <typename Lock>
    void scheduled_thread_pool<Scheduler>::stop_locked(Lock& l, bool blocking)
    {
        LTM_(info).format("stop: {} blocking({})", id_.name(), blocking);

        if (!threads_.empty())
        {
            // wait for all work to be done before requesting threads to shut
            // down, but only if all threads were successfully initialized
            if (blocking)
            {
                bool must_wait = true;
                for (auto const& thread : threads_)
                {
                    // skip this if already stopped
                    if (!thread.joinable())
                    {
                        must_wait = false;
                        break;
                    }
                }

                if (must_wait)
                {
                    wait(l);
                }
            }

            // wake up if suspended
            resume_internal(blocking, throws);

            // set state to stopping
            sched_->Scheduler::set_all_states_at_least(hpx::state::stopping);

            // make sure we're not waiting
            sched_->Scheduler::do_some_work(static_cast<std::size_t>(-1));

            if (blocking)
            {
                for (std::size_t i = 0; i != threads_.size(); ++i)
                {
                    // skip this if already stopped
                    if (!threads_[i].joinable())
                        continue;

                    // make sure no OS thread is waiting
                    LTM_(info).format("stop: {} notify_all", id_.name());

                    sched_->Scheduler::do_some_work(
                        static_cast<std::size_t>(-1));

                    LTM_(info).format("stop: {} join:{}", id_.name(), i);

                    {
                        // unlock the lock while joining
                        unlock_guard<Lock> ul(l);
                        remove_processing_unit_internal(i);
                    }
                }
                threads_.clear();
            }
        }
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::stop(
        std::unique_lock<std::mutex>& l, bool blocking)
    {
        HPX_ASSERT(l.owns_lock());
        return stop_locked(l, blocking);
    }

    template <typename Scheduler>
    struct scheduled_thread_pool<Scheduler>::startup_state
    {
        explicit startup_state(std::size_t workers)
          : ready(static_cast<std::ptrdiff_t>(workers))
        {
        }

        std::latch ready;
        std::latch release{1};
        // Written by the caller before releasing the workers.
        bool cancelled = false;
    };

    template <typename Scheduler>
    bool hpx::threads::detail::scheduled_thread_pool<Scheduler>::run(
        std::unique_lock<std::mutex>& l, std::size_t pool_threads)
    {
        HPX_ASSERT(l.owns_lock());

        LTM_(info).format("run: {} number of processing units available: {}",
            id_.name(), threads::hardware_concurrency());
        LTM_(info).format(
            "run: {} creating {} OS thread(s)", id_.name(), pool_threads);

        if (0 == pool_threads)
        {
            HPX_THROW_EXCEPTION(
                hpx::error::bad_parameter, "run", "number of threads is zero");
        }

        if (!threads_.empty() ||
            sched_->Scheduler::has_reached_state(hpx::state::running))
        {
            return true;    // do nothing if already running
        }

        init_perf_counter_data(pool_threads);
        this->init_pool_time_scale();

        LTM_(info).format(
            "run: {} timestamp_scale: {}", id_.name(), timestamp_scale_);

        // run threads and wait for initialization to complete
        std::size_t thread_num = 0;
        auto const startup = std::make_shared<startup_state>(pool_threads);
        try
        {
            topology const& topo = create_topology();

            for (/**/; thread_num != pool_threads; ++thread_num)
            {
                std::size_t global_thread_num =
                    this->thread_offset_ + thread_num;
                threads::mask_cref_type mask =
                    affinity_data_.get_pu_mask(topo, global_thread_num);

                // thread_num ordering: 1. threads of default pool
                //                      2. threads of first special pool
                //                      3. etc.
                // get_pu_mask expects index according to the ordering of masks
                // in affinity_data::affinity_masks_
                // which is in order of occupied PU
                LTM_(info).format("run: {} create OS thread {}: will run "
                                  "on processing units "
                                  "within this mask: {}",
                    id_.name(), global_thread_num,
                    hpx::threads::to_string(mask));

                // create a new thread
                add_processing_unit_internal(
                    thread_num, global_thread_num, startup);
            }

            // wait for all threads to have started up
            startup->ready.wait();

            HPX_ASSERT(
                pool_threads == static_cast<std::size_t>(thread_count_.load()));
            startup->release.count_down();
        }
        catch (std::exception const& e)
        {
            LTM_(always).format(
                "run: {} failed with: {}", id_.name(), e.what());

            // Release only the workers that were launched. They exit
            // without entering the scheduling loop.
            startup->ready.count_down(
                static_cast<std::ptrdiff_t>(pool_threads - thread_num));
            startup->ready.wait();
            startup->cancelled = true;
            startup->release.count_down();
            for (std::size_t i = 0; i != thread_num; ++i)
            {
                unlock_guard<std::unique_lock<std::mutex>> ul(l);
                remove_processing_unit_internal(i);
            }
            threads_.clear();

            return false;
        }

        LTM_(info).format("run: {} running", id_.name());
        return true;
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::resume_internal(
        bool blocking, error_code& ec)
    {
        // clang-format off
        for (std::size_t virt_core = 0; virt_core != threads_.size();
            ++virt_core)
        // clang-format on
        {
            this->sched_->Scheduler::resume(virt_core);
        }

        if (blocking)
        {
            // clang-format off
            for (std::size_t virt_core = 0; virt_core != threads_.size();
                ++virt_core)
            // clang-format on
            {
                if (threads_[virt_core].joinable())
                {
                    resume_processing_unit_direct(virt_core, ec);
                }
            }
        }
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::resume_direct(error_code& ec)
    {
        this->resume_internal(true, ec);
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::suspend_internal(error_code& ec)
    {
        auto const has_threads = [this]() {
            return this->sched_->Scheduler::get_thread_count() >
                this->get_background_thread_count();
        };

        while (true)
        {
            util::yield_while(
                has_threads, "scheduled_thread_pool::suspend_internal");

            for (std::size_t i = 0; i != threads_.size(); ++i)
            {
                hpx::state expected = hpx::state::running;
                sched_->Scheduler::get_state(i).compare_exchange_strong(
                    expected, hpx::state::pre_sleep);
            }

            for (std::size_t i = 0; i != threads_.size(); ++i)
            {
                suspend_processing_unit_direct(i, ec);
                if (ec)
                    return;
            }

            // no thread can move between queues while all workers sleep, so
            // this count is exact
            if (!has_threads())
                return;

            resume_internal(true, ec);
            if (ec)
                return;
        }
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::suspend_direct(error_code& ec)
    {
        if (threads::get_self_ptr() && hpx::this_thread::get_pool() == this)
        {
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduled_thread_pool<Scheduler>::suspend_direct",
                "cannot suspend a pool from itself");
            return;
        }

        this->suspend_internal(ec);
    }

    template <typename Scheduler>
    void hpx::threads::detail::scheduled_thread_pool<Scheduler>::thread_func(
        std::size_t thread_num, std::size_t global_thread_num,
        std::shared_ptr<startup_state> const& startup)
    {
        topology const& topo = create_topology();

        // Set the affinity for the current thread, unless it is not bound.
        threads::mask_type const mask =
            affinity_data_.get_binding_mask(topo, global_thread_num);

        if (LHPX_ENABLED(debug))
            topo.write_to_log();

        error_code ec(throwmode::lightweight);
        if (any(mask))
        {
            topo.set_thread_affinity_mask(mask, ec);
            if (ec)
            {
                LTM_(warning).format("thread_func: {} setting thread affinity "
                                     "on OS thread {} failed with: {}",
                    id_.name(), global_thread_num, ec.get_message());
            }
        }
        else
        {
            LTM_(debug).format("thread_func: {} setting thread affinity on OS "
                               "thread {} was explicitly disabled.",
                id_.name(), global_thread_num);
        }

        // Setting priority of worker threads to a lower priority, this needs to
        // be done in order to give the parcel pool threads higher priority
        if (get_scheduler()->has_scheduler_mode(
                policies::scheduler_mode::reduce_thread_priority, thread_num))
        {
            topo.reduce_thread_priority(ec);
            if (ec)
            {
                LTM_(warning).format("thread_func: {} reducing thread priority "
                                     "on OS thread {} failed with: {}",
                    id_.name(), global_thread_num, ec.get_message());
            }
        }

        // manage the number of this thread in its TSS
        init_tss_helper<Scheduler> tss_helper(
            *this, thread_num, global_thread_num);

        ++thread_count_;

        // set state to running
        std::atomic<hpx::state>& state =
            sched_->Scheduler::get_state(thread_num);
        [[maybe_unused]] hpx::state const oldstate =
            state.exchange(hpx::state::running);
        HPX_ASSERT(oldstate <= hpx::state::running);

        startup->ready.count_down();
        startup->release.wait();
        if (startup->cancelled)
        {
            --thread_count_;
            state.store(hpx::state::stopped);
            return;
        }

        LTM_(info).format(
            "thread_func: {} starting OS thread: {}", id_.name(), thread_num);

        try
        {
            try
            {
                auto on_exit =
                    hpx::experimental::scope_exit([this] { --thread_count_; });

                // run the work queue
                [[maybe_unused]] hpx::threads::coroutines::
                    prepare_main_thread const main_thread;

                // run main Scheduler loop until terminated
                scheduling_counter_data& counter_data =
                    counter_data_[thread_num];

                detail::scheduling_counters counters(
                    counter_data.executed_threads_,
                    counter_data.executed_thread_phases_,
                    counter_data.tfunc_times_, counter_data.exec_times_,
                    counter_data.idle_loop_counts_,
                    counter_data.busy_loop_counts_,
#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
                    counter_data.tasks_active_,
                    counter_data.background_duration_,
                    counter_data.background_send_duration_,
                    counter_data.background_receive_duration_);
#else
                    counter_data.tasks_active_);
#endif    // HPX_HAVE_BACKGROUND_THREAD_COUNTERS

                detail::scheduling_callbacks callbacks(
                    util::deferred_call(    //-V107
                        &Scheduler::idle_callback, sched_.get(), thread_num),
                    nullptr, nullptr, max_background_threads_,
                    max_idle_loop_count_, max_busy_loop_count_);
                callbacks.fast_idle_runs_ = &counter_data.fast_idle_runs_;

                if (get_scheduler()->has_scheduler_mode(
                        policies::scheduler_mode::do_background_work,
                        thread_num) &&
                    network_background_callback_)
                {
#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
                    callbacks.background_ = util::deferred_call(    //-V107
                        network_background_callback_, global_thread_num,
                        std::ref(counter_data.background_send_duration_),
                        std::ref(counter_data.background_receive_duration_));
#else
                    callbacks.background_ = util::deferred_call(    //-V107
                        network_background_callback_, global_thread_num);
#endif
                }

                detail::scheduling_loop(
                    thread_num, *sched_, counters, callbacks);

                // the OS thread is allowed to exit only if no more HPX
                // threads exist or if some other thread has terminated
                HPX_ASSERT(
                    (sched_->Scheduler::get_thread_count(
                         thread_schedule_state::suspended,
                         thread_priority::default_, thread_num) == 0 &&
                        sched_->Scheduler::get_queue_length(thread_num) == 0) ||
                    sched_->Scheduler::get_state(thread_num) >
                        hpx::state::stopping);
            }
            catch (hpx::exception const& e)
            {
                LFATAL_.format("thread_func: {} thread_num:{} : caught "
                               "hpx::exception: {}, aborted thread execution",
                    id_.name(), global_thread_num, e.what());

                report_error(global_thread_num, std::current_exception());
                return;
            }
            catch (std::system_error const& e)
            {
                LFATAL_.format(
                    "thread_func: {} thread_num:{} : caught "
                    "std::system_error: {}, aborted thread execution",
                    id_.name(), global_thread_num, e.what());

                report_error(global_thread_num, std::current_exception());
                return;
            }
            catch (std::exception const& e)
            {
                // Repackage exceptions to avoid slicing.
                hpx::throw_with_info(
                    hpx::exception(hpx::error::unhandled_exception, e.what()));
            }
        }
        catch (...)
        {
            LFATAL_.format("thread_func: {} thread_num:{} : caught "
                           "unexpected exception, aborted thread execution",
                id_.name(), global_thread_num);

            report_error(global_thread_num, std::current_exception());
            return;
        }

        LTM_(info).format("thread_func: {} thread_num: {}, ending OS thread, "
                          "executed {} HPX threads",
            id_.name(), global_thread_num,
            counter_data_[thread_num].executed_threads_.load());
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::create_thread(
        thread_init_data& data, thread_id_ref_type& id, error_code& ec)
    {
        // verify state
        if (thread_count_ == 0)
        {
            if (sched_->Scheduler::has_reached_state(hpx::state::stopping))
            {
                // don't schedule new threads any more if the runtime is being
                // torn down
                HPX_THROWS_IF(ec, hpx::error::invalid_status,
                    "thread_pool<Scheduler>::create_thread",
                    "runtime is being shut down, not creating any new threads");
                return;
            }

            if (!sched_->Scheduler::is_state(hpx::state::running))
            {
                // thread-manager is not currently running
                HPX_THROWS_IF(ec, hpx::error::invalid_status,
                    "thread_pool<Scheduler>::create_thread",
                    "invalid state: thread pool is not running");
                return;
            }
        }

        // A thread created from outside the workers of this pool can arrive
        // while the last worker leaves (see begin_outside_creation); an HPX
        // thread of this pool keeps its worker in the scheduling loop
        bool const from_outside =
            !(threads::get_self_ptr() && hpx::this_thread::get_pool() == this);
        if (from_outside && !sched_->Scheduler::begin_outside_creation())
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "thread_pool<Scheduler>::create_thread",
                "runtime is being shut down, not creating any new threads");
            return;
        }
        auto const end_outside_creation = hpx::experimental::scope_exit([&] {
            if (from_outside)
                sched_->Scheduler::end_outside_creation();
        });

        if (data.schedulehint.runs_as_child_mode() ==
                hpx::threads::thread_execution_hint::run_as_child &&
            !sched_->Scheduler::supports_direct_execution())
        {
            data.schedulehint.runs_as_child_mode(
                hpx::threads::thread_execution_hint::none);
        }

        detail::create_thread(sched_.get(), data, id, ec);    //-V601

        // update statistics
        ++tasks_scheduled_;
    }

    template <typename Scheduler>
    thread_id_ref_type scheduled_thread_pool<Scheduler>::create_work(
        thread_init_data& data, error_code& ec)
    {
        // verify state
        if (thread_count_ == 0)
        {
            if (sched_->Scheduler::has_reached_state(hpx::state::stopping))
            {
                // don't schedule new threads any more if the runtime is being
                // torn down
                HPX_THROWS_IF(ec, hpx::error::invalid_status,
                    "thread_pool<Scheduler>::create_work",
                    "runtime is being shut down, not creating any new threads");
                return invalid_thread_id;
            }

            if (!sched_->Scheduler::is_state(hpx::state::running))
            {
                // thread-manager is not currently running
                HPX_THROWS_IF(ec, hpx::error::invalid_status,
                    "thread_pool<Scheduler>::create_work",
                    "invalid state: thread pool is not running");
                return invalid_thread_id;
            }
        }

        // A thread created from outside the workers of this pool can arrive
        // while the last worker leaves (see begin_outside_creation); an HPX
        // thread of this pool keeps its worker in the scheduling loop
        bool const from_outside =
            !(threads::get_self_ptr() && hpx::this_thread::get_pool() == this);
        if (from_outside && !sched_->Scheduler::begin_outside_creation())
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "thread_pool<Scheduler>::create_work",
                "runtime is being shut down, not creating any new threads");
            return invalid_thread_id;
        }
        auto const end_outside_creation = hpx::experimental::scope_exit([&] {
            if (from_outside)
                sched_->Scheduler::end_outside_creation();
        });

        if (data.schedulehint.runs_as_child_mode() ==
                hpx::threads::thread_execution_hint::run_as_child &&
            !sched_->Scheduler::supports_direct_execution())
        {
            data.schedulehint.runs_as_child_mode(
                hpx::threads::thread_execution_hint::none);
        }

        thread_id_ref_type id =
            detail::create_work(sched_.get(), data, ec);    //-V601

        // update statistics
        ++tasks_scheduled_;

        return id;
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    thread_state scheduled_thread_pool<Scheduler>::set_state(
        thread_id_type const& id, thread_schedule_state new_state,
        thread_restart_state new_state_ex, thread_priority priority,
        error_code& ec)
    {
        return detail::set_thread_state(id, new_state,    //-V107
            new_state_ex, priority,
            thread_schedule_hint(
                static_cast<std::int16_t>(detail::get_local_thread_num_tss())),
            true, ec);
    }

    template <typename Scheduler>
    thread_id_ref_type scheduled_thread_pool<Scheduler>::set_state(
        hpx::chrono::steady_time_point const& abs_time,
        thread_id_type const& id, thread_schedule_state newstate,
        thread_restart_state newstate_ex, thread_priority priority,
        error_code& ec)
    {
        return detail::set_thread_state_timed(sched_.get(), abs_time, id,
            newstate, newstate_ex, priority,
            thread_schedule_hint(
                static_cast<std::int16_t>(detail::get_local_thread_num_tss())),
            nullptr, true, ec);
    }

    ///////////////////////////////////////////////////////////////////////////
    // performance counters

    // the value of a worker's counter, or of a plain reset value
    constexpr std::int64_t counter_value(std::int64_t const value) noexcept
    {
        return value;
    }

    inline std::int64_t counter_value(
        detail::single_writer_counter const& counter) noexcept
    {
        return counter.load();
    }

    inline std::int64_t counter_value(std::atomic<bool> const& flag) noexcept
    {
        return flag.load(std::memory_order_relaxed) ? 1 : 0;
    }

    template <typename InIter, typename OutIter, typename ProjSrc,
        typename ProjDest>
    OutIter copy_projected(InIter first, InIter last, OutIter dest,
        ProjSrc&& srcproj, ProjDest&& destproj)
    {
        while (first != last)
        {
            HPX_INVOKE(destproj, *dest++) =
                counter_value(HPX_INVOKE(srcproj, *first++));
        }
        return dest;
    }

    template <typename InIter, typename T, typename Proj>
    T accumulate_projected(InIter first, InIter last, T init, Proj&& proj)
    {
        while (first != last)
        {
            init = HPX_MOVE(init) + counter_value(HPX_INVOKE(proj, *first++));
        }
        return init;
    }

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_executed_threads(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t executed_threads;
        std::int64_t reset_executed_threads;

        if (num != static_cast<std::size_t>(-1))
        {
            executed_threads = counter_data_[num].executed_threads_.load();
            reset_executed_threads = counter_data_[num].reset_executed_threads_;

            if (reset)    //-V1051
                counter_data_[num].reset_executed_threads_ = executed_threads;
        }
        else
        {
            executed_threads = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::executed_threads_);
            reset_executed_threads = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_executed_threads_);

            if (reset)    //-V1051
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::executed_threads_,
                    &scheduling_counter_data::reset_executed_threads_);
            }
        }

        HPX_ASSERT(executed_threads >= reset_executed_threads);

        return executed_threads - reset_executed_threads;
    }
#endif

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_executed_threads() const
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t const executed_threads =
            accumulate_projected(counter_data_.begin(), counter_data_.end(),
                static_cast<std::int64_t>(0),
                &scheduling_counter_data::executed_threads_);

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
        std::int64_t const reset_executed_threads =
            accumulate_projected(counter_data_.begin(), counter_data_.end(),
                static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_executed_threads_);

        HPX_ASSERT(executed_threads >= reset_executed_threads);
        return executed_threads - reset_executed_threads;
#else
        return executed_threads;
#endif
    }

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_executed_thread_phases(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t executed_phases;
        std::int64_t reset_executed_phases;

        if (num != static_cast<std::size_t>(-1))
        {
            executed_phases = counter_data_[num].executed_thread_phases_.load();
            reset_executed_phases =
                counter_data_[num].reset_executed_thread_phases_;

            if (reset)    //-V1051
                counter_data_[num].reset_executed_thread_phases_ =
                    executed_phases;
        }
        else
        {
            executed_phases = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::executed_thread_phases_);
            reset_executed_phases = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_executed_thread_phases_);

            if (reset)    //-V1051
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::executed_thread_phases_,
                    &scheduling_counter_data::reset_executed_thread_phases_);
            }
        }

        HPX_ASSERT(executed_phases >= reset_executed_phases);

        return executed_phases - reset_executed_phases;
    }

    // Only called on worker num's own OS thread, which is also the only one
    // the scheduling loop updates these counters from.
    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::add_directly_executed_thread(
        std::size_t num)
    {
        HPX_ASSERT(num < counter_data_.size());

        counter_data_[num].executed_threads_.add(1);
        counter_data_[num].executed_thread_phases_.add(1);
    }

#if defined(HPX_HAVE_THREAD_IDLE_RATES)
    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_thread_phase_duration(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t exec_total;
        std::int64_t num_phases;
        std::int64_t reset_exec_total;
        std::int64_t reset_num_phases;

        if (num != static_cast<std::size_t>(-1))
        {
            exec_total = counter_data_[num].exec_times_.load();
            num_phases = counter_data_[num].executed_thread_phases_.load();

            reset_exec_total =
                counter_data_[num].reset_thread_phase_duration_times_;
            reset_num_phases = counter_data_[num].reset_thread_phase_duration_;

            if (reset)
            {
                counter_data_[num].reset_thread_phase_duration_ = num_phases;
                counter_data_[num].reset_thread_phase_duration_times_ =
                    exec_total;
            }
        }
        else
        {
            exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::exec_times_);
            num_phases = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::executed_thread_phases_);

            reset_exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_phase_duration_times_);
            reset_num_phases = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_phase_duration_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::exec_times_,
                    &scheduling_counter_data::
                        reset_thread_phase_duration_times_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::executed_thread_phases_,
                    &scheduling_counter_data::reset_thread_phase_duration_);
            }
        }

        HPX_ASSERT(exec_total >= reset_exec_total);
        HPX_ASSERT(num_phases >= reset_num_phases);

        exec_total -= reset_exec_total;
        num_phases -= reset_num_phases;

        return static_cast<std::int64_t>(
            (static_cast<double>(exec_total) * timestamp_scale_) /
            static_cast<double>(num_phases));
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_thread_duration(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t exec_total;
        std::int64_t num_threads;
        std::int64_t reset_exec_total;
        std::int64_t reset_num_threads;

        if (num != static_cast<std::size_t>(-1))
        {
            exec_total = counter_data_[num].exec_times_.load();
            num_threads = counter_data_[num].executed_threads_.load();

            reset_exec_total = counter_data_[num].reset_thread_duration_times_;
            reset_num_threads = counter_data_[num].reset_thread_duration_;

            if (reset)
            {
                counter_data_[num].reset_thread_duration_ = num_threads;
                counter_data_[num].reset_thread_duration_times_ = exec_total;
            }
        }
        else
        {
            exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::exec_times_);
            num_threads = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::executed_threads_);

            reset_exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_duration_times_);
            reset_num_threads = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_duration_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::exec_times_,
                    &scheduling_counter_data::reset_thread_duration_times_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::executed_threads_,
                    &scheduling_counter_data::reset_thread_duration_);
            }
        }

        HPX_ASSERT(exec_total >= reset_exec_total);
        HPX_ASSERT(num_threads >= reset_num_threads);

        exec_total -= reset_exec_total;
        num_threads -= reset_num_threads;

        return static_cast<std::int64_t>(
            (static_cast<double>(exec_total) * timestamp_scale_) /
            static_cast<double>(num_threads));
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_thread_phase_overhead(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t exec_total;
        std::int64_t tfunc_total;
        std::int64_t num_phases;

        std::int64_t reset_exec_total;
        std::int64_t reset_tfunc_total;
        std::int64_t reset_num_phases;

        if (num != static_cast<std::size_t>(-1))
        {
            exec_total = counter_data_[num].exec_times_.load();
            tfunc_total = counter_data_[num].tfunc_times_.load();
            num_phases = counter_data_[num].executed_thread_phases_.load();

            reset_exec_total =
                counter_data_[num].reset_thread_phase_overhead_times_;
            reset_tfunc_total =
                counter_data_[num].reset_thread_phase_overhead_times_total_;
            reset_num_phases = counter_data_[num].reset_thread_phase_overhead_;

            if (reset)
            {
                counter_data_[num].reset_thread_phase_overhead_times_ =
                    exec_total;
                counter_data_[num].reset_thread_phase_overhead_times_total_ =
                    tfunc_total;
                counter_data_[num].reset_thread_phase_overhead_ = num_phases;
            }
        }
        else
        {
            exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::exec_times_);
            tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::tfunc_times_);
            num_phases = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::executed_thread_phases_);

            reset_exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_phase_overhead_times_);
            reset_tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::
                    reset_thread_phase_overhead_times_total_);
            reset_num_phases = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_phase_overhead_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::exec_times_,
                    &scheduling_counter_data::
                        reset_thread_phase_overhead_times_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::tfunc_times_,
                    &scheduling_counter_data::
                        reset_thread_phase_overhead_times_total_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::executed_thread_phases_,
                    &scheduling_counter_data::reset_thread_phase_overhead_);
            }
        }

        HPX_ASSERT(exec_total >= reset_exec_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);
        HPX_ASSERT(num_phases >= reset_num_phases);

        exec_total -= reset_exec_total;
        tfunc_total -= reset_tfunc_total;
        num_phases -= reset_num_phases;

        if (num_phases == 0)    // avoid division by zero
            return 0;

        HPX_ASSERT(tfunc_total >= exec_total);

        return static_cast<std::int64_t>(
            static_cast<double>(tfunc_total - exec_total) * timestamp_scale_ /
            static_cast<double>(num_phases));
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_thread_overhead(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t exec_total;
        std::int64_t tfunc_total;
        std::int64_t num_threads;

        std::int64_t reset_exec_total;
        std::int64_t reset_tfunc_total;
        std::int64_t reset_num_threads;

        if (num != static_cast<std::size_t>(-1))
        {
            exec_total = counter_data_[num].exec_times_.load();
            tfunc_total = counter_data_[num].tfunc_times_.load();
            num_threads = counter_data_[num].executed_threads_.load();

            reset_exec_total = counter_data_[num].reset_thread_overhead_times_;
            reset_tfunc_total =
                counter_data_[num].reset_thread_overhead_times_total_;
            reset_num_threads = counter_data_[num].reset_thread_overhead_;

            if (reset)
            {
                counter_data_[num].reset_thread_overhead_times_ = exec_total;
                counter_data_[num].reset_thread_overhead_times_total_ =
                    tfunc_total;
                counter_data_[num].reset_thread_overhead_ = num_threads;
            }
        }
        else
        {
            exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::exec_times_);
            tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::tfunc_times_);
            num_threads = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::executed_threads_);

            reset_exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_overhead_times_);
            reset_tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_overhead_times_total_);
            reset_num_threads = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_thread_overhead_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::exec_times_,
                    &scheduling_counter_data::reset_thread_overhead_times_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::tfunc_times_,
                    &scheduling_counter_data::
                        reset_thread_overhead_times_total_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::executed_thread_phases_,
                    &scheduling_counter_data::reset_thread_overhead_);
            }
        }

        HPX_ASSERT(exec_total >= reset_exec_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);
        HPX_ASSERT(num_threads >= reset_num_threads);

        exec_total -= reset_exec_total;
        tfunc_total -= reset_tfunc_total;
        num_threads -= reset_num_threads;

        if (num_threads == 0)    // avoid division by zero
            return 0;

        HPX_ASSERT(tfunc_total >= exec_total);

        return static_cast<std::int64_t>(
            static_cast<double>(tfunc_total - exec_total) * timestamp_scale_ /
            static_cast<double>(num_threads));
    }

    template <typename Scheduler>
    std::int64_t
    scheduled_thread_pool<Scheduler>::get_cumulative_thread_duration(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t exec_total;
        std::int64_t reset_exec_total;

        if (num != static_cast<std::size_t>(-1))
        {
            exec_total = counter_data_[num].exec_times_.load();
            reset_exec_total =
                counter_data_[num].reset_cumulative_thread_duration_;

            if (reset)    //-V1051
            {
                counter_data_[num].reset_cumulative_thread_duration_ =
                    exec_total;
            }
        }
        else
        {
            exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::exec_times_);
            reset_exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_cumulative_thread_duration_);

            if (reset)    //-V1051
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::exec_times_,
                    &scheduling_counter_data::
                        reset_cumulative_thread_duration_);
            }
        }

        HPX_ASSERT(exec_total >= reset_exec_total);

        exec_total -= reset_exec_total;

        return static_cast<std::int64_t>(
            static_cast<double>(exec_total) * timestamp_scale_);
    }

    template <typename Scheduler>
    std::int64_t
    scheduled_thread_pool<Scheduler>::get_cumulative_thread_overhead(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t exec_total;
        std::int64_t reset_exec_total;
        std::int64_t tfunc_total;
        std::int64_t reset_tfunc_total;

        if (num != static_cast<std::size_t>(-1))
        {
            exec_total = counter_data_[num].exec_times_.load();
            tfunc_total = counter_data_[num].tfunc_times_.load();

            reset_exec_total =
                counter_data_[num].reset_cumulative_thread_overhead_;
            reset_tfunc_total =
                counter_data_[num].reset_cumulative_thread_overhead_total_;

            if (reset)
            {
                counter_data_[num].reset_cumulative_thread_overhead_ =
                    exec_total;
                counter_data_[num].reset_cumulative_thread_overhead_total_ =
                    tfunc_total;
            }
        }
        else
        {
            exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::exec_times_);
            reset_exec_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_cumulative_thread_overhead_);

            tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::tfunc_times_);
            reset_tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::
                    reset_cumulative_thread_overhead_total_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::exec_times_,
                    &scheduling_counter_data::
                        reset_cumulative_thread_overhead_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::tfunc_times_,
                    &scheduling_counter_data::
                        reset_cumulative_thread_overhead_total_);
            }
        }

        HPX_ASSERT(exec_total >= reset_exec_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);

        exec_total -= reset_exec_total;
        tfunc_total -= reset_tfunc_total;

        return static_cast<std::int64_t>((static_cast<double>(tfunc_total) -
                                             static_cast<double>(exec_total)) *
            timestamp_scale_);
    }
#endif    // HPX_HAVE_THREAD_IDLE_RATES
#endif    // HPX_HAVE_THREAD_CUMULATIVE_COUNTS

#if defined(HPX_HAVE_BACKGROUND_THREAD_COUNTERS) &&                            \
    defined(HPX_HAVE_THREAD_IDLE_RATES)
    ////////////////////////////////////////////////////////////
    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_background_overhead(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t bg_total;
        std::int64_t reset_bg_total;
        std::int64_t tfunc_total;
        std::int64_t reset_tfunc_total;

        if (num != std::size_t(-1))
        {
            tfunc_total = counter_data_[num].tfunc_times_.load();
            reset_tfunc_total =
                counter_data_[num].reset_background_tfunc_times_;

            bg_total = counter_data_[num].background_duration_.load();
            reset_bg_total = counter_data_[num].reset_background_overhead_;

            if (reset)
            {
                counter_data_[num].reset_background_overhead_ = bg_total;
                counter_data_[num].reset_background_tfunc_times_ = tfunc_total;
            }
        }
        else
        {
            tfunc_total =
                accumulate_projected(counter_data_.begin(), counter_data_.end(),
                    std::int64_t(0), &scheduling_counter_data::tfunc_times_);
            reset_tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::reset_background_tfunc_times_);

            bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::background_duration_);
            reset_bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::reset_background_overhead_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::tfunc_times_,
                    &scheduling_counter_data::reset_background_tfunc_times_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::background_duration_,
                    &scheduling_counter_data::reset_background_overhead_);
            }
        }

        HPX_ASSERT(bg_total >= reset_bg_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);

        if (tfunc_total == 0)    // avoid division by zero
            return 1000LL;

        tfunc_total -= reset_tfunc_total;
        bg_total -= reset_bg_total;

        // this is now a 0.1 %
        return std::int64_t((double(bg_total) / tfunc_total) * 1000);
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_background_work_duration(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t bg_total;
        std::int64_t reset_bg_total;

        if (num != std::size_t(-1))
        {
            bg_total = counter_data_[num].background_duration_.load();
            reset_bg_total = counter_data_[num].reset_background_duration_;

            if (reset)
            {
                counter_data_[num].reset_background_duration_ = bg_total;
            }
        }
        else
        {
            bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::background_duration_);
            reset_bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::reset_background_duration_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::background_duration_,
                    &scheduling_counter_data::reset_background_duration_);
            }
        }

        HPX_ASSERT(bg_total >= reset_bg_total);
        bg_total -= reset_bg_total;
        return std::int64_t(double(bg_total) * timestamp_scale_);
    }

    ////////////////////////////////////////////////////////////
    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_background_send_overhead(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t bg_total;
        std::int64_t reset_bg_total;
        std::int64_t tfunc_total;
        std::int64_t reset_tfunc_total;

        if (num != std::size_t(-1))
        {
            tfunc_total = counter_data_[num].tfunc_times_.load();
            reset_tfunc_total =
                counter_data_[num].reset_background_send_tfunc_times_;

            bg_total = counter_data_[num].background_send_duration_.load();
            reset_bg_total = counter_data_[num].reset_background_send_overhead_;

            if (reset)
            {
                counter_data_[num].reset_background_send_overhead_ = bg_total;
                counter_data_[num].reset_background_send_tfunc_times_ =
                    tfunc_total;
            }
        }
        else
        {
            tfunc_total =
                accumulate_projected(counter_data_.begin(), counter_data_.end(),
                    std::int64_t(0), &scheduling_counter_data::tfunc_times_);
            reset_tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::reset_background_send_tfunc_times_);

            bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::background_send_duration_);
            reset_bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::reset_background_send_overhead_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::tfunc_times_,
                    &scheduling_counter_data::
                        reset_background_send_tfunc_times_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::background_send_duration_,
                    &scheduling_counter_data::reset_background_send_overhead_);
            }
        }

        HPX_ASSERT(bg_total >= reset_bg_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);

        if (tfunc_total == 0)    // avoid division by zero
            return 1000LL;

        tfunc_total -= reset_tfunc_total;
        bg_total -= reset_bg_total;

        // this is now a 0.1 %
        return std::int64_t((double(bg_total) / tfunc_total) * 1000);
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_background_send_duration(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t bg_total;
        std::int64_t reset_bg_total;

        if (num != std::size_t(-1))
        {
            bg_total = counter_data_[num].background_send_duration_.load();
            reset_bg_total = counter_data_[num].reset_background_send_duration_;

            if (reset)
            {
                counter_data_[num].reset_background_send_duration_ = bg_total;
            }
        }
        else
        {
            bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::background_send_duration_);
            reset_bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::reset_background_send_duration_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::background_send_duration_,
                    &scheduling_counter_data::reset_background_send_duration_);
            }
        }

        HPX_ASSERT(bg_total >= reset_bg_total);
        bg_total -= reset_bg_total;
        return std::int64_t(double(bg_total) * timestamp_scale_);
    }

    ////////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    std::int64_t
    scheduled_thread_pool<Scheduler>::get_background_receive_overhead(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t bg_total;
        std::int64_t reset_bg_total;
        std::int64_t tfunc_total;
        std::int64_t reset_tfunc_total;

        if (num != std::size_t(-1))
        {
            tfunc_total = counter_data_[num].tfunc_times_.load();
            reset_tfunc_total =
                counter_data_[num].reset_background_receive_tfunc_times_;

            bg_total = counter_data_[num].background_receive_duration_.load();
            reset_bg_total =
                counter_data_[num].reset_background_receive_overhead_;

            if (reset)
            {
                counter_data_[num].reset_background_receive_overhead_ =
                    bg_total;
                counter_data_[num].reset_background_receive_tfunc_times_ =
                    tfunc_total;
            }
        }
        else
        {
            tfunc_total =
                accumulate_projected(counter_data_.begin(), counter_data_.end(),
                    std::int64_t(0), &scheduling_counter_data::tfunc_times_);
            reset_tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::
                    reset_background_receive_tfunc_times_);

            bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::background_receive_duration_);
            reset_bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::reset_background_receive_overhead_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::tfunc_times_,
                    &scheduling_counter_data::
                        reset_background_receive_tfunc_times_);
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::background_receive_duration_,
                    &scheduling_counter_data::
                        reset_background_receive_overhead_);
            }
        }

        HPX_ASSERT(bg_total >= reset_bg_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);

        if (tfunc_total == 0)    // avoid division by zero
            return 1000LL;

        tfunc_total -= reset_tfunc_total;
        bg_total -= reset_bg_total;

        // this is now a 0.1 %
        return std::int64_t((double(bg_total) / tfunc_total) * 1000);
    }

    template <typename Scheduler>
    std::int64_t
    scheduled_thread_pool<Scheduler>::get_background_receive_duration(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t bg_total;
        std::int64_t reset_bg_total;

        if (num != std::size_t(-1))
        {
            bg_total = counter_data_[num].background_receive_duration_.load();
            reset_bg_total =
                counter_data_[num].reset_background_receive_duration_;

            if (reset)
            {
                counter_data_[num].reset_background_receive_duration_ =
                    bg_total;
            }
        }
        else
        {
            bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::background_receive_duration_);
            reset_bg_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), std::int64_t(0),
                &scheduling_counter_data::reset_background_receive_duration_);

            if (reset)
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::background_receive_duration_,
                    &scheduling_counter_data::
                        reset_background_receive_duration_);
            }
        }

        HPX_ASSERT(bg_total >= reset_bg_total);
        bg_total -= reset_bg_total;
        return std::int64_t(double(bg_total) * timestamp_scale_);
    }
#endif    // HPX_HAVE_BACKGROUND_THREAD_COUNTERS

    ///////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_cumulative_duration(
        std::size_t num, bool reset)
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t tfunc_total;
        std::int64_t reset_tfunc_total;

        if (num != static_cast<std::size_t>(-1))
        {
            tfunc_total = counter_data_[num].tfunc_times_.load();
            reset_tfunc_total = counter_data_[num].reset_tfunc_times_;

            if (reset)    //-V1051
                counter_data_[num].reset_tfunc_times_ = tfunc_total;
        }
        else
        {
            tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::tfunc_times_);
            reset_tfunc_total = accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_tfunc_times_);

            if (reset)    //-V1051
            {
                copy_projected(counter_data_.begin(), counter_data_.end(),
                    counter_data_.begin(),
                    &scheduling_counter_data::tfunc_times_,
                    &scheduling_counter_data::reset_tfunc_times_);
            }
        }

        HPX_ASSERT(tfunc_total >= reset_tfunc_total);

        tfunc_total -= reset_tfunc_total;

        return static_cast<std::int64_t>(
            static_cast<double>(tfunc_total) * timestamp_scale_);
    }

#if defined(HPX_HAVE_THREAD_IDLE_RATES)
#if defined(HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES)
    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::avg_creation_idle_rate(
        std::size_t, bool reset) noexcept
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        double const creation_total =
            static_cast<double>(sched_->Scheduler::get_creation_time(reset));

        std::int64_t exec_total =
            accumulate_projected(counter_data_.begin(), counter_data_.end(),
                std::int64_t(0), &scheduling_counter_data::exec_times_);
        std::int64_t tfunc_total =
            accumulate_projected(counter_data_.begin(), counter_data_.end(),
                std::int64_t(0), &scheduling_counter_data::tfunc_times_);

        std::int64_t reset_exec_total = accumulate_projected(
            counter_data_.begin(), counter_data_.end(), std::int64_t(0),
            &scheduling_counter_data::reset_creation_idle_rate_time_);
        std::int64_t reset_tfunc_total = accumulate_projected(
            counter_data_.begin(), counter_data_.end(), std::int64_t(0),
            &scheduling_counter_data::reset_creation_idle_rate_time_total_);

        if (reset)
        {
            // Copy tfunc first: a worker adds a phase to exec before it
            // updates tfunc, so a phase that ends between the two copies
            // can then only make the next idle time larger, not negative.
            copy_projected(counter_data_.begin(), counter_data_.end(),
                counter_data_.begin(), &scheduling_counter_data::tfunc_times_,
                &scheduling_counter_data::reset_creation_idle_rate_time_total_);
            copy_projected(counter_data_.begin(), counter_data_.end(),
                counter_data_.begin(), &scheduling_counter_data::exec_times_,
                &scheduling_counter_data::reset_creation_idle_rate_time_);
        }

        HPX_ASSERT(exec_total >= reset_exec_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);

        exec_total -= reset_exec_total;
        tfunc_total -= reset_tfunc_total;

        // The two times are read separately while the workers update them,
        // so exec can be a little larger than tfunc. Treat that like no idle
        // time, which also avoids a division by zero.
        if (tfunc_total <= exec_total)
            return 10000LL;

        double const percent =
            (creation_total / double(tfunc_total - exec_total));
        return std::int64_t(10000. * percent);    // 0.01 percent
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::avg_cleanup_idle_rate(
        std::size_t, bool reset) noexcept
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        double const cleanup_total =
            static_cast<double>(sched_->Scheduler::get_cleanup_time(reset));

        std::int64_t exec_total =
            accumulate_projected(counter_data_.begin(), counter_data_.end(),
                std::int64_t(0), &scheduling_counter_data::exec_times_);
        std::int64_t tfunc_total =
            accumulate_projected(counter_data_.begin(), counter_data_.end(),
                std::int64_t(0), &scheduling_counter_data::tfunc_times_);

        std::int64_t reset_exec_total = accumulate_projected(
            counter_data_.begin(), counter_data_.end(), std::int64_t(0),
            &scheduling_counter_data::reset_cleanup_idle_rate_time_);
        std::int64_t reset_tfunc_total = accumulate_projected(
            counter_data_.begin(), counter_data_.end(), std::int64_t(0),
            &scheduling_counter_data::reset_cleanup_idle_rate_time_total_);

        if (reset)
        {
            // Copy tfunc first: a worker adds a phase to exec before it
            // updates tfunc, so a phase that ends between the two copies
            // can then only make the next idle time larger, not negative.
            copy_projected(counter_data_.begin(), counter_data_.end(),
                counter_data_.begin(), &scheduling_counter_data::tfunc_times_,
                &scheduling_counter_data::reset_cleanup_idle_rate_time_total_);
            copy_projected(counter_data_.begin(), counter_data_.end(),
                counter_data_.begin(), &scheduling_counter_data::exec_times_,
                &scheduling_counter_data::reset_cleanup_idle_rate_time_);
        }

        HPX_ASSERT(exec_total >= reset_exec_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);

        exec_total -= reset_exec_total;
        tfunc_total -= reset_tfunc_total;

        // The two times are read separately while the workers update them,
        // so exec can be a little larger than tfunc. Treat that like no idle
        // time, which also avoids a division by zero.
        if (tfunc_total <= exec_total)
            return 10000LL;

        double const percent =
            (cleanup_total / double(tfunc_total - exec_total));
        return std::int64_t(10000. * percent);    // 0.01 percent
    }
#endif    // HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::avg_idle_rate_all(
        bool reset) noexcept
    {
        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t exec_total = accumulate_projected(counter_data_.begin(),
            counter_data_.end(), static_cast<std::int64_t>(0),
            &scheduling_counter_data::exec_times_);
        std::int64_t tfunc_total = accumulate_projected(counter_data_.begin(),
            counter_data_.end(), static_cast<std::int64_t>(0),
            &scheduling_counter_data::tfunc_times_);

        std::int64_t const reset_exec_total =
            accumulate_projected(counter_data_.begin(), counter_data_.end(),
                static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_idle_rate_time_);
        std::int64_t const reset_tfunc_total =
            accumulate_projected(counter_data_.begin(), counter_data_.end(),
                static_cast<std::int64_t>(0),
                &scheduling_counter_data::reset_idle_rate_time_total_);

        if (reset)
        {
            copy_projected(counter_data_.begin(), counter_data_.end(),
                counter_data_.begin(), &scheduling_counter_data::exec_times_,
                &scheduling_counter_data::reset_idle_rate_time_);
            copy_projected(counter_data_.begin(), counter_data_.end(),
                counter_data_.begin(), &scheduling_counter_data::tfunc_times_,
                &scheduling_counter_data::reset_idle_rate_time_total_);
        }

        HPX_ASSERT(exec_total >= reset_exec_total);
        HPX_ASSERT(tfunc_total >= reset_tfunc_total);

        exec_total -= reset_exec_total;
        tfunc_total -= reset_tfunc_total;

        // the ratio of the summed times; the last value if no time moved
        return idle_rate_all_.update(exec_total, tfunc_total);
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::avg_idle_rate(
        std::size_t num, bool reset) noexcept
    {
        if (num == static_cast<std::size_t>(-1))
            return avg_idle_rate_all(reset);

        std::lock_guard<std::mutex> const l(reset_values_mtx_);

        std::int64_t exec_time = counter_data_[num].exec_times_.load();
        std::int64_t tfunc_time = counter_data_[num].tfunc_times_.load();
        std::int64_t const reset_exec_time =
            counter_data_[num].reset_idle_rate_time_;
        std::int64_t const reset_tfunc_time =
            counter_data_[num].reset_idle_rate_time_total_;

        if (reset)
        {
            counter_data_[num].reset_idle_rate_time_ = exec_time;
            counter_data_[num].reset_idle_rate_time_total_ = tfunc_time;
        }

        HPX_ASSERT(exec_time >= reset_exec_time);
        HPX_ASSERT(tfunc_time >= reset_tfunc_time);

        exec_time -= reset_exec_time;
        tfunc_time -= reset_tfunc_time;

        // the last value if no time moved
        return counter_data_[num].idle_rate_.update(exec_time, tfunc_time);
    }
#endif    // HPX_HAVE_THREAD_IDLE_RATES

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_idle_loop_count(
        std::size_t num, bool /* reset */)
    {
        if (num == static_cast<std::size_t>(-1))
        {
            return accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::idle_loop_counts_);
        }
        return counter_data_[num].idle_loop_counts_.load();
    }

    template <typename Scheduler>
    fast_idle_runs scheduled_thread_pool<Scheduler>::get_fast_idle_runs(
        std::size_t num_thread) const
    {
        if (num_thread == static_cast<std::size_t>(-1))
        {
            fast_idle_runs result;
            for (auto const& data : counter_data_)
            {
                fast_idle_runs const runs = data.fast_idle_runs_.snapshot();
                result.count += runs.count;
                result.rounds += runs.rounds;
                result.time_ns += runs.time_ns;
            }
            return result;
        }
        return counter_data_[num_thread].fast_idle_runs_.snapshot();
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_busy_loop_count(
        std::size_t num, bool /* reset */)
    {
        if (num == static_cast<std::size_t>(-1))
        {
            return accumulate_projected(counter_data_.begin(),
                counter_data_.end(), static_cast<std::int64_t>(0),
                &scheduling_counter_data::busy_loop_counts_);
        }
        return counter_data_[num].busy_loop_counts_.load();
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_scheduler_utilization()
        const
    {
        // no worker runs before run() and after stop()
        std::int64_t const count = thread_count_.load();
        if (count == 0)
        {
            return 0;
        }

        return (accumulate_projected(counter_data_.begin(), counter_data_.end(),
                    static_cast<std::int64_t>(0),
                    &scheduling_counter_data::tasks_active_) *
                   100) /
            count;
    }

    template <typename Scheduler>
    std::int64_t scheduled_thread_pool<Scheduler>::get_idle_core_count() const
    {
        std::int64_t count = 0;
        std::size_t i = 0;
        for (auto const& data : counter_data_)
        {
            if (!data.tasks_active_.load(std::memory_order_relaxed) &&
                sched_->Scheduler::is_core_idle(i))
            {
                ++count;
            }
            ++i;
        }
        return count;
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::get_idle_core_mask(
        mask_type& mask) const
    {
        std::size_t i = 0;
        for (auto const& data : counter_data_)
        {
            if (!data.tasks_active_.load(std::memory_order_relaxed) &&
                sched_->Scheduler::is_core_idle(i))
            {
                set(mask, i);
            }
            ++i;
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::init_perf_counter_data(
        std::size_t pool_threads)
    {
        // the counters are atomics, which can't be moved, so the storage is
        // replaced (before the workers start) only when its size changes
        if (counter_data_.size() != pool_threads)
        {
            counter_data_ = std::vector<scheduling_counter_data>(pool_threads);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::add_processing_unit_internal(
        std::size_t virt_core, std::size_t thread_num,
        std::shared_ptr<startup_state> startup, error_code& ec)
    {
        std::unique_lock<typename Scheduler::pu_mutex_type> l(
            sched_->Scheduler::get_pu_mutex(virt_core));

        if (threads_.size() <= virt_core)
            threads_.resize(virt_core + 1);

        if (threads_[virt_core].joinable())
        {
            l.unlock();
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduled_thread_pool<Scheduler>::add_processing_unit",
                "the given virtual core has already been added to this "
                "thread pool");
            return;
        }

        std::atomic<hpx::state>& state =
            sched_->Scheduler::get_state(virt_core);
        [[maybe_unused]] hpx::state const oldstate =
            state.exchange(hpx::state::initialized);
        HPX_ASSERT(oldstate == hpx::state::stopped ||
            oldstate == hpx::state::initialized);

        threads_[virt_core] = std::thread(&scheduled_thread_pool::thread_func,
            this, virt_core, thread_num, HPX_MOVE(startup));

        if (&ec != &throws)
            ec = make_success_code();
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::remove_processing_unit_internal(
        std::size_t virt_core, error_code& ec)
    {
        std::unique_lock<typename Scheduler::pu_mutex_type> l(
            sched_->Scheduler::get_pu_mutex(virt_core));

        if (threads_.size() <= virt_core || !threads_[virt_core].joinable())
        {
            l.unlock();
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduled_thread_pool<Scheduler>::remove_processing_unit",
                "the given virtual core has already been stopped to run on "
                "this thread pool");
            return;
        }

        std::atomic<hpx::state>& state =
            sched_->Scheduler::get_state(virt_core);

        // inform the scheduler to stop the virtual core
        hpx::state const oldstate = state.exchange(hpx::state::stopping);

        if (oldstate > hpx::state::stopping)
        {
            // If thread was terminating or already stopped we don't want to
            // change the value back to stopping, so we restore the old state.
            state.store(oldstate);
        }

        HPX_ASSERT(oldstate == hpx::state::starting ||
            oldstate == hpx::state::running ||
            oldstate == hpx::state::stopping ||
            oldstate == hpx::state::stopped ||
            oldstate == hpx::state::terminating);

        std::thread t;
        std::swap(threads_[virt_core], t);

        l.unlock();

        if (threads::get_self_ptr() && this == hpx::this_thread::get_pool())
        {
            std::size_t thread_num = thread_offset_ + virt_core;

            util::yield_while(
                [thread_num]() {
                    return thread_num == hpx::get_worker_thread_num();
                },
                "scheduled_thread_pool::remove_processing_unit_internal");
        }

        t.join();
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::suspend_processing_unit_direct(
        std::size_t virt_core, error_code& ec)
    {
        // Yield to other HPX threads if lock is not available to avoid
        // deadlocks when multiple HPX threads try to resume or suspend pus.
        std::unique_lock<typename Scheduler::pu_mutex_type> l(
            sched_->Scheduler::get_pu_mutex(virt_core), std::defer_lock);

        util::yield_while_lock([&l]() { return !l.try_lock(); },
            "scheduled_thread_pool::suspend_processing_unit_direct");

        if (threads_.size() <= virt_core || !threads_[virt_core].joinable())
        {
            l.unlock();
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduled_thread_pool<Scheduler>::suspend_processing_unit_"
                "direct",
                "the given virtual core has already been stopped to run on "
                "this thread pool");
            return;
        }

        std::atomic<hpx::state>& state =
            sched_->Scheduler::get_state(virt_core);

        // Inform the scheduler to suspend the virtual core only if running
        hpx::state expected = hpx::state::running;
        state.compare_exchange_strong(expected, hpx::state::pre_sleep);

        l.unlock();

        HPX_ASSERT(expected == hpx::state::running ||
            expected == hpx::state::pre_sleep ||
            expected == hpx::state::sleeping);

        util::yield_while(
            [&state]() { return state.load() == hpx::state::pre_sleep; },
            "scheduled_thread_pool::suspend_processing_unit_direct");
    }

    template <typename Scheduler>
    void scheduled_thread_pool<Scheduler>::resume_processing_unit_direct(
        std::size_t virt_core, error_code& ec)
    {
        // Yield to other HPX threads if lock is not available to avoid
        // deadlocks when multiple HPX threads try to resume or suspend pus.
        std::unique_lock<typename Scheduler::pu_mutex_type> l(
            sched_->Scheduler::get_pu_mutex(virt_core), std::defer_lock);
        util::yield_while_lock([&l]() { return !l.try_lock(); },
            "scheduled_thread_pool::resume_processing_unit_direct");

        if (threads_.size() <= virt_core || !threads_[virt_core].joinable())
        {
            l.unlock();
            HPX_THROWS_IF(ec, hpx::error::bad_parameter,
                "scheduled_thread_pool<Scheduler>::resume_processing_unit",
                "the given virtual core has already been stopped to run on "
                "this thread pool");
            return;
        }

        l.unlock();

        std::atomic<hpx::state>& state =
            sched_->Scheduler::get_state(virt_core);

        util::yield_while(
            [this, &state, virt_core]() {
                this->sched_->Scheduler::resume(virt_core);
                return state.load() == hpx::state::sleeping;
            },
            "scheduled_thread_pool::resume_processing_unit_direct");
    }
}    // namespace hpx::threads::detail
