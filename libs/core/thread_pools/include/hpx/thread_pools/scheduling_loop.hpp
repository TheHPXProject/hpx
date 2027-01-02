//  Copyright (c) 2007-2027 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/hardware.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/tracing.hpp>
#include <hpx/thread_pools/detail/background_thread.hpp>
#include <hpx/thread_pools/detail/scheduling_callbacks.hpp>
#include <hpx/thread_pools/detail/scheduling_counters.hpp>
#include <hpx/thread_pools/detail/scheduling_log.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <utility>
#endif

namespace hpx::threads::detail {

    ///////////////////////////////////////////////////////////////////////
#ifdef HPX_HAVE_THREAD_IDLE_RATES
    struct idle_collect_rate
    {
        idle_collect_rate(single_writer_counter& tfunc_time,
            single_writer_counter& exec_time) noexcept
          : start_timestamp_(
                static_cast<std::int64_t>(util::hardware::timestamp()))
          , tfunc_time_(tfunc_time)
          , exec_time_(exec_time)
        {
        }

        void collect_exec_time(std::uint64_t timestamp) const noexcept
        {
            exec_time_.add(static_cast<std::int64_t>(
                util::hardware::timestamp() - timestamp));
        }

        void take_snapshot() noexcept
        {
            if (tfunc_time_.load() == static_cast<std::int64_t>(-1))
            {
                start_timestamp_ =
                    static_cast<std::int64_t>(util::hardware::timestamp());
                tfunc_time_.store(0);
                exec_time_.store(0);
            }
            else
            {
                tfunc_time_.store(
                    static_cast<std::int64_t>(util::hardware::timestamp()) -
                    start_timestamp_);
            }
        }

        std::int64_t start_timestamp_;
        single_writer_counter& tfunc_time_;
        single_writer_counter& exec_time_;
    };
#else
    struct idle_collect_rate
    {
        explicit constexpr idle_collect_rate(
            single_writer_counter&, single_writer_counter&) noexcept
        {
        }
    };
#endif

    ///////////////////////////////////////////////////////////////////////////
    // In fast idle mode the empty rounds of the scheduling loop before a
    // backoff step last about as long as the step, at most
    // hpx.fast_idle_cap_time (see scheduler_base::idle_round_limit). A round
    // reads the queues of the other workers and gets slower when many of them
    // are awake; a fixed count of rounds then keeps a worker awake longer, so
    // more workers are still awake at the next burst of work and the rounds
    // stay slow (two stable states, one with most workers awake). The
    // scheduler turns the time into a number of rounds with the worker's rate
    // of rounds, which the loop measures here on every run of rounds that
    // starts after a step and ends in the next one, with one clock read
    // before and one after the step, none in the rounds: when the rounds get
    // slower, the next runs have fewer of them. All of it runs out of line,
    // in step(), entered in fast idle mode only, so that the loop's code is
    // unchanged in normal mode, where the worker that creates threads is
    // sensitive to the loop's code.
    class fast_idle_rate
    {
        using clock = std::chrono::steady_clock;

        // runs of fewer rounds give the rate too coarsely (the two clock
        // reads and the step's own work weigh in): they are added up until
        // they have this many, and the rate is taken over them together.
        // So a rate that is too low (from a run that had threads in it, see
        // step) makes its limits short, but not for good: the short runs
        // still give a new rate.
        static constexpr std::int64_t min_measured_rounds = 8;

    public:
        // A backoff step in fast idle mode: measure the run of rounds before
        // it (if it started after the previous step and no thread was run
        // since, busy_loop_count unchanged) and hand its rate to the
        // scheduler, take the step (outer), and start the next run. Returns
        // where idle_loop_count starts (0), or -1 if no step was taken. The
        // state is per worker thread, so that the scheduling loop holds none
        // of it. busy_loop_count wraps after max_busy_loop_count + 1 threads,
        // so after exactly that many between two steps a run with threads in
        // it is measured: its rate is too low, the next run is shorter, and
        // the step after it measures a run of empty rounds again. Detecting
        // the wrap would take code in the loop, which this stays out of.
        template <typename Outer, typename SchedulingPolicy>
        HPX_NOINLINE static std::int64_t step(Outer& outer,
            SchedulingPolicy& scheduler, std::size_t num_thread,
            scheduling_callbacks const& params, std::int64_t idle_loop_count,
            std::int64_t busy_loop_count)
        {
            static thread_local fast_idle_rate rate;
            return rate.step_impl(outer, scheduler, num_thread, params,
                idle_loop_count, busy_loop_count);
        }

    private:
        template <typename Outer, typename SchedulingPolicy>
        std::int64_t step_impl(Outer& outer, SchedulingPolicy& scheduler,
            std::size_t num_thread, scheduling_callbacks const& params,
            std::int64_t idle_loop_count, std::int64_t busy_loop_count)
        {
            if (timed_ && busy_loop_count == busy_loop_count_ &&
                &scheduler == scheduler_)
            {
                measure(scheduler, num_thread, params, idle_loop_count);
            }
            timed_ = false;

            if (!outer())
            {
                return -1;
            }

            start_time_ = clock::now();
            busy_loop_count_ = busy_loop_count;
            scheduler_ = &scheduler;
            timed_ = true;
            return 0;
        }

        template <typename SchedulingPolicy>
        void measure(SchedulingPolicy& scheduler, std::size_t num_thread,
            scheduling_callbacks const& params,
            std::int64_t const rounds) noexcept
        {
            auto const ns =
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    clock::now() - start_time_)
                    .count();
            if (ns <= 0 || rounds <= 0)
            {
                return;
            }

            // the worker's counters of the measured runs
            if (params.fast_idle_runs_ != nullptr)
            {
                params.fast_idle_runs_->add_run(
                    rounds, static_cast<std::int64_t>(ns));
            }

            // the rate over the last run of rounds, or over the last short
            // runs together once they have enough rounds
            short_rounds_ += rounds;
            short_ns_ += ns;
            if (short_rounds_ >= min_measured_rounds)
            {
                scheduler.set_idle_rounds_rate(num_thread,
                    static_cast<double>(short_rounds_) * 1000.0 /
                        static_cast<double>(short_ns_));
                short_rounds_ = 0;
                short_ns_ = 0;
            }
        }

        // the runs since the rate was last measured (see min_measured_rounds)
        std::int64_t short_rounds_ = 0;
        std::int64_t short_ns_ = 0;
        std::int64_t busy_loop_count_ = 0;
        clock::time_point start_time_{};
        void const* scheduler_ = nullptr;
        bool timed_ = false;
    };

    // The idle callback (params.outer_) after a run of empty rounds: returns
    // where idle_loop_count starts after it, or -1 if it didn't take a step.
    // In fast idle mode through the measurement of the rate of the rounds.
    // Out of line, so that the scheduling loop's code stays as small as
    // before the measurement.
    template <typename SchedulingPolicy>
    HPX_NOINLINE std::int64_t call_outer(scheduling_callbacks& params,
        SchedulingPolicy& scheduler, std::size_t num_thread,
        std::int64_t idle_loop_count, std::int64_t busy_loop_count)
    {
        if (params.outer_.empty())
        {
            return -1;
        }
        if (scheduler.has_scheduler_mode(
                policies::scheduler_mode::fast_idle_mode, num_thread))
        {
            return fast_idle_rate::step(params.outer_, scheduler, num_thread,
                params, idle_loop_count, busy_loop_count);
        }
        return params.outer_() ? 0 : -1;
    }

    ///////////////////////////////////////////////////////////////////////////
    // What a worker does in its scheduling loop while its pool is stopping. The
    // workers leave together once no thread is left (see
    // scheduler_base::wait_for_leaving). Until then they run, steal, and do
    // background work as if the pool was running. The functions called from the
    // loop are out of line, so that they don't slow it down while the pool is
    // running.
    template <typename SchedulingPolicy>
    class leaving_worker
    {
    public:
        leaving_worker(
            SchedulingPolicy& scheduler, std::size_t const num_thread) noexcept
          : scheduler_(scheduler)
          , num_thread_(num_thread)
        {
            scheduler_.SchedulingPolicy::enter_scheduling_loop();
        }

        // A worker that exits the loop in any other way (terminating, an
        // exception) is no longer counted either, so that the others don't
        // wait for it.
        ~leaving_worker()
        {
            if (!waiting_)
                scheduler_.SchedulingPolicy::abandon_scheduling_loop();
        }

        leaving_worker(leaving_worker const&) = delete;
        leaving_worker(leaving_worker&&) = delete;
        leaving_worker& operator=(leaving_worker const&) = delete;
        leaving_worker& operator=(leaving_worker&&) = delete;

        // whether this worker has no work and waits until all may leave
        [[nodiscard]] bool is_waiting() const noexcept
        {
            return waiting_;
        }

        // One round of a waiting worker. Ends the waiting if there are threads
        // again. Returns true if the worker is to exit its scheduling loop.
        HPX_NOINLINE bool wait(std::atomic<hpx::state>& this_state,
            scheduling_callbacks& params, std::int64_t& idle_loop_count,
            std::int64_t const busy_loop_count, background_work& background,
            thread_id_ref_type& next_thrd,
            hpx::execution_base::this_thread::detail::agent_storage*&
                context_storage)
        {
            if (scheduler_.SchedulingPolicy::may_leave())
            {
                end_background_thread(background, next_thrd, context_storage);

                // Another worker may have ended threads of this one's queues
                // after this one had started to wait. From here on the workers
                // only end their background threads. What that or something
                // outside the pool (if it held the last reference to a thread)
                // adds later is left to the destructor of the queue.
                scheduler_.SchedulingPolicy::cleanup_terminated(
                    num_thread_, true);

                this_state.store(hpx::state::stopped);
                return true;
            }
            if (this_state.load(std::memory_order_relaxed) ==
                hpx::state::terminating)
            {
                end_background_thread(background, next_thrd, context_storage);
                return true;
            }

            if (scheduler_.has_work_for(num_thread_,
                    scheduler_.has_scheduler_mode(
                        policies::scheduler_mode::enable_stealing,
                        num_thread_)))
            {
                // before this worker touches any queue
                waiting_ = !scheduler_.SchedulingPolicy::resume_work();
                return false;
            }

            // neither poll nor do background work, that could create threads
            if (++idle_loop_count <= scheduler_.idle_round_limit(num_thread_,
                                         params.max_idle_loop_count_))
            {
                return false;
            }

            if (std::int64_t const start = call_outer(params, scheduler_,
                    num_thread_, idle_loop_count, busy_loop_count);
                start >= 0)
            {
                idle_loop_count = start;
                context_storage = hpx::execution_base::this_thread::detail::
                    get_agent_storage();
            }

            // A thread of another worker may need this one's background work,
            // see try_to_wait.
            if (has_threads())
            {
                waiting_ = !scheduler_.SchedulingPolicy::resume_work();
            }
            // normally the last worker to wait has done this
            else if (!scheduler_.SchedulingPolicy::check_waiting_workers())
            {
                waiting_ = false;
            }
            return false;
        }

        // Called if this worker found nothing to run. It starts to wait for the
        // others once no thread is left. While there are threads it goes on,
        // even if it can't run any of them: a thread may be suspended until the
        // background work of this very worker reports that a parcel has been
        // sent, as some parcelports give each worker a network device or a
        // completion queue of its own. Returns true if the rest of the round is
        // to be skipped.
        //
        // The background thread of a waiting worker stays, but doesn't run. So
        // starting to wait and going on neither creates nor ends a thread. That
        // matters, as has_threads adds up counters that other workers change
        // meanwhile: a background thread that is just being created, ended or
        // cleaned up may be taken for a thread that is left, and the worker
        // goes on for nothing. If that made it create a background thread again
        // and end it a little later, others would take this one for a thread
        // that is left, and with enough workers that never ended.
        HPX_NOINLINE bool try_to_wait(background_work& background,
            thread_id_ref_type& next_thrd,
            hpx::execution_base::this_thread::detail::agent_storage*
                context_storage,
            bool const enable_stealing)
        {
            if (!scheduler_.SchedulingPolicy::cleanup_terminated(
                    num_thread_, true) ||
                scheduler_.has_work_for(num_thread_, enable_stealing) ||
                has_threads())
            {
                return false;
            }

            if (background.in_round())
            {
                // This round has yielded, normally for a moment: the next steps
                // go on with it.
                if (++unfinished_rounds_ <= max_unfinished_rounds)
                    return false;

                // It may need the background work of another worker to go on.
                // As a regular thread it keeps all workers from waiting until
                // it is done.
                unfinished_rounds_ = 0;
                background.replace(next_thrd, context_storage);
                return true;
            }
            unfinished_rounds_ = 0;

            // a waiting worker doesn't poll
            background.release_polling_role();
            waiting_ = scheduler_.SchedulingPolicy::wait_for_leaving();
            return true;
        }

    private:
        // The background thread of a waiting worker is between two rounds of
        // its work (see try_to_wait), so it only exits and creates no threads.
        static void end_background_thread(background_work& background,
            thread_id_ref_type& next_thrd,
            hpx::execution_base::this_thread::detail::agent_storage*
                context_storage)
        {
            HPX_ASSERT(!background.in_round());
            background.stop(next_thrd, context_storage);
            HPX_ASSERT(!next_thrd);
        }

        // whether any worker has threads, apart from the background threads
        [[nodiscard]] bool has_threads() const
        {
            return scheduler_.SchedulingPolicy::get_thread_count() >
                scheduler_.SchedulingPolicy::get_background_thread_count();
        }

        // how often in a row a worker that could wait goes on with a round of
        // its background work before it leaves the round to the scheduler
        static constexpr int max_unfinished_rounds = 16;

        SchedulingPolicy& scheduler_;
        std::size_t const num_thread_;
        int unfinished_rounds_ = 0;
        bool waiting_ = false;
    };

    ///////////////////////////////////////////////////////////////////////////
    template <typename SchedulingPolicy>
    void scheduling_loop(std::size_t num_thread, SchedulingPolicy& scheduler,
        scheduling_counters& counters, scheduling_callbacks& params)
    {
        std::atomic<hpx::state>& this_state = scheduler.get_state(num_thread);
        hpx::tracing::loop_context trace_ctx;

        // the loop counts in local copies (it passes idle_loop_count to the
        // background thread functions by reference) and publishes them to the
        // counters once per iteration
        std::int64_t idle_loop_count = counters.idle_loop_count_.load();
        std::int64_t busy_loop_count = counters.busy_loop_count_.load();
        auto const publish_loop_counts = [&]() noexcept {
            counters.idle_loop_count_.store(idle_loop_count);
            counters.busy_loop_count_.store(busy_loop_count);
        };
        auto publish_on_exit =
            hpx::experimental::scope_exit(publish_loop_counts);

#ifdef HPX_HAVE_THREAD_IDLE_RATES
        idle_collect_rate idle_rate(counters.tfunc_time_, counters.exec_time_);
        auto tfunc_time_collector = hpx::experimental::scope_exit(
            [&idle_rate] { idle_rate.take_snapshot(); });
#endif

        leaving_worker<SchedulingPolicy> leaving(scheduler, num_thread);

        // do background work in parcel layer and in agas
        background_work background(
            scheduler, num_thread, params, counters, idle_loop_count);
        background.start();

        // a worker that leaves its scheduling loop doesn't poll anymore
        auto const release_role = hpx::experimental::scope_exit(
            [&]() noexcept { background.release_polling_role(); });

        hpx::execution_base::this_thread::detail::agent_storage*
            context_storage =
                hpx::execution_base::this_thread::detail::get_agent_storage();

        // number of empty loop iterations after which staged threads are
        // stolen if fast idle mode is off (max_idle_loop_count / 2, unless the
        // scheduler starts earlier, see get_steal_staged_threshold)
        std::int64_t const steal_staged_threshold =
            (std::min) (scheduler.get_steal_staged_threshold(),
                params.max_idle_loop_count_ / 2);

        std::int64_t yields_without_work = 0;
        auto added = static_cast<std::size_t>(-1);
        thread_id_ref_type next_thrd;
        while (true)
        {
            publish_loop_counts();

            hpx::state const loop_state =
                this_state.load(std::memory_order_relaxed);
            bool const stopping = loop_state == hpx::state::stopping;
            if (HPX_UNLIKELY(loop_state >= hpx::state::stopping) &&
                leaving.is_waiting())
            {
                if (leaving.wait(this_state, params, idle_loop_count,
                        busy_loop_count, background, next_thrd,
                        context_storage))
                {
                    break;
                }
                continue;
            }

            thread_id_ref_type thrd;
            if (HPX_UNLIKELY(next_thrd))
            {
                thrd = HPX_MOVE(next_thrd);
                next_thrd = thread_id_ref_type();
            }

            // Get the next HPX thread from the queue
            bool running = stopping || loop_state < hpx::state::pre_sleep;

            // extract the stealing mode once per loop iteration
            bool const enable_stealing = scheduler.has_scheduler_mode(
                policies::scheduler_mode::enable_stealing, num_thread);

            // stealing staged threads is enabled if:
            // - fast idle mode is on: same as normal stealing
            // - fast idle mode off: only after normal stealing has failed for
            //                       a while (see steal_staged_threshold)
            bool enable_stealing_staged = enable_stealing;
            if (enable_stealing_staged &&
                !scheduler.has_scheduler_mode(
                    policies::scheduler_mode::fast_idle_mode, num_thread))
            {
                enable_stealing_staged =
                    idle_loop_count > steal_staged_threshold;
            }

            if (HPX_LIKELY(thrd ||
                    scheduler.get_next_thread(
                        num_thread, running, thrd, enable_stealing)))
            {
                HPX_ASSERT(get_thread_id_data(thrd)->get_scheduler_base() ==
                    &scheduler);

                // a tuner may count where the idle period ended (before the
                // backoff count is reset)
                scheduler.on_found_work(num_thread, idle_loop_count);
                idle_loop_count = 0;
                ++busy_loop_count;

                // stop do_some_work from notifying this (now busy) worker
                scheduler.reset_idle_backoff(num_thread);

                // Only pending HPX threads will be executed. Any non-pending
                // HPX threads are leftovers from a set_state() call for a
                // previously pending HPX thread (see comments above).
                auto* thrdptr = get_thread_id_data(thrd);
                thread_state state = thrdptr->get_state();
                thread_schedule_state state_val = state.state();

                if (HPX_LIKELY(thread_schedule_state::pending == state_val))
                {
                    // switch the state of the thread to active and back to what
                    // the thread reports as its return value

                    {
                        // tries to set state to active (only if state is still
                        // the same as 'state')
                        detail::switch_status thrd_stat(thrd, state);
                        if (HPX_LIKELY(thrd_stat.is_valid() &&
                                thrd_stat.get_previous() ==
                                    thread_schedule_state::pending))
                        {
                            detail::write_state_log(scheduler, num_thread, thrd,
                                thrd_stat.get_previous(),
                                thread_schedule_state::active);

                            hpx::tracing::task_executing(thrdptr);

#ifdef HPX_HAVE_THREAD_IDLE_RATES
                            auto tfunc_time_collector_inner =
                                hpx::experimental::scope_exit([&idle_rate] {
                                    idle_rate.take_snapshot();
                                });
#endif
                            // thread returns new required state store the
                            // returned state in the thread
                            {
                                counters.is_active_.store(
                                    true, std::memory_order_relaxed);
                                auto utilization =
                                    hpx::experimental::scope_exit(
                                        [&is_active = counters.is_active_] {
                                            is_active.store(false,
                                                std::memory_order_relaxed);
                                        });

                                hpx::tracing::region rctx(trace_ctx,
                                    threads::get_region_init_data(thrdptr),
                                    num_thread);

                                hpx::tracing::fiber_region fctx(
                                    threads::get_fiber_region_init_data(
                                        thrdptr),
                                    num_thread);

#ifdef HPX_HAVE_THREAD_IDLE_RATES
                                // Record time elapsed in thread changing state
                                // and add to aggregate execution time.
                                auto exec_time_collector =
                                    hpx::experimental::scope_exit(
                                        [&idle_rate,
                                            ts = util::hardware::timestamp()] {
                                            idle_rate.collect_exec_time(ts);
                                        });
#endif
                                // get the tracing data, in case we are
                                // resuming the thread and have to restore any
                                // leaf timers from direct actions, etc.
                                hpx::tracing::scoped_task_timer profiler(
                                    thrdptr->get_timer_data());

                                thrd_stat = (*thrdptr)(context_storage);

                                auto prev_state = thrd_stat.get_previous();
                                auto on_exit =
                                    hpx::experimental::scope_exit([&] {
                                        if (prev_state ==
                                            thread_schedule_state::terminated)
                                        {
                                            hpx::tracing::task_completed(
                                                thrdptr);
                                        }
                                    });
                                profiler.handle_post_execution(
                                    thrdptr, prev_state);
                            }

                            detail::write_state_log(scheduler, num_thread, thrd,
                                thread_schedule_state::active,
                                thrd_stat.get_previous());

#ifdef HPX_HAVE_THREAD_CUMULATIVE_COUNTS
                            counters.executed_thread_phases_.add(1);
#endif
                        }
                        else
                        {
                            // some other worker-thread got in between and
                            // started executing this HPX-thread, we just
                            // continue with the next one
                            thrd_stat.disable_restore();
                            detail::write_state_log_warning(scheduler,
                                num_thread, thrd, state_val, "no execution");
                            continue;
                        }

                        // store and retrieve the new state in the thread
                        if (HPX_UNLIKELY(!thrd_stat.store_state(state)))
                        {
                            // some other worker-thread got in between and
                            // changed the state of this thread, we just
                            // continue with the next one
                            detail::write_state_log_warning(scheduler,
                                num_thread, thrd, state_val, "no state change");
                            continue;
                        }

                        state_val = state.state();

#ifdef HPX_HAVE_THREAD_CUMULATIVE_COUNTS
                        // A queue may still contain another entry for this
                        // thread. Count only the entry that executed it.
                        if (state_val == thread_schedule_state::deleted ||
                            state_val == thread_schedule_state::terminated)
                        {
                            counters.executed_threads_.add(1);
                        }
#endif

                        // any exception thrown from the thread will reset its
                        // state at this point

                        // handle next thread id if given (switch directly to
                        // this thread)
                        next_thrd = thrd_stat.move_next_thread();
                    }

                    // Re-add this work item to our list of work items if the
                    // HPX thread should be re-scheduled. If the HPX thread is
                    // suspended now we just keep it in the map of threads.
                    if (HPX_UNLIKELY(
                            state_val == thread_schedule_state::pending))
                    {
                        if (HPX_LIKELY(next_thrd == nullptr))
                        {
                            // A lone polling thread resets idle_loop_count
                            // on each yield. Let the local priority queue
                            // scheduler probe for staged work periodically.
                            // Work-requesting schedulers still see an idle
                            // count of zero here.
                            bool steal = enable_stealing_staged;
                            if (!steal && enable_stealing &&
                                ++yields_without_work > steal_staged_threshold)
                            {
                                // Avoid scanning victims when a pending
                                // thread in our own queue prevents stealing
                                // staged work. has_work_for also sees pending
                                // threads in the shared low priority queue.
                                // They do not prevent stealing, but a polling
                                // worker never gets to them and skips this
                                // probe while they remain pending.
                                yields_without_work = 0;
                                steal =
                                    !scheduler.has_work_for(num_thread, false);
                            }
                            scheduler.wait_or_add_new(num_thread, running,
                                idle_loop_count, steal, added);
                            if (added != 0)
                                yields_without_work = 0;
                        }

                        // schedule this thread again, make sure it ends up at
                        // the end of the queue
                        auto priority = thrdptr->get_priority();
                        scheduler.SchedulingPolicy::schedule_thread_last(
                            HPX_MOVE(thrd),
                            threads::thread_schedule_hint(
                                static_cast<std::int16_t>(num_thread)),
                            priority != threads::thread_priority::bound,
                            priority);

                        scheduler.SchedulingPolicy::do_some_work(num_thread);
                    }
                    else if (HPX_UNLIKELY(state_val ==
                                 thread_schedule_state::pending_boost))
                    {
                        [[maybe_unused]] auto oldstate =
                            thrdptr->set_state(thread_schedule_state::pending);

                        // A bound thread has to resume on this worker thread,
                        // it may hold locks that are tied to the OS thread.
                        // Boosting its priority would move it to a queue
                        // other worker threads steal from.
                        bool const is_bound = thrdptr->get_priority() ==
                            threads::thread_priority::bound;
                        auto const boosted_priority = is_bound ?
                            threads::thread_priority::bound :
                            thread_priority::boost;

                        if (HPX_LIKELY(!next_thrd))
                        {
                            // reschedule this thread right away if the
                            // background work will be triggered
                            if (HPX_UNLIKELY(busy_loop_count >
                                    params.max_busy_loop_count_))
                            {
                                next_thrd = HPX_MOVE(thrd);
                            }
                            else
                            {
                                // schedule other work
                                scheduler.wait_or_add_new(num_thread, running,
                                    idle_loop_count, enable_stealing_staged,
                                    added);

                                // schedule this thread again immediately with
                                // boosted priority
                                scheduler.SchedulingPolicy::schedule_thread(
                                    HPX_MOVE(thrd),
                                    threads::thread_schedule_hint(
                                        static_cast<std::int16_t>(num_thread)),
                                    !is_bound, boosted_priority);

                                scheduler.SchedulingPolicy::do_some_work(
                                    num_thread);
                            }
                        }
                        else if (HPX_LIKELY(next_thrd != thrd))
                        {
                            // schedule this thread again immediately with
                            // boosted priority
                            scheduler.SchedulingPolicy::schedule_thread(
                                HPX_MOVE(thrd),
                                threads::thread_schedule_hint(
                                    static_cast<std::int16_t>(num_thread)),
                                !is_bound, boosted_priority);

                            scheduler.SchedulingPolicy::do_some_work(
                                num_thread);
                        }
                    }
                }
                else if (HPX_UNLIKELY(
                             thread_schedule_state::active == state_val &&
                             !get_thread_id_data(thrd)->runs_as_child()))
                {
                    write_rescheduling_log_warning(scheduler, num_thread, thrd);

                    // re-schedule thread, if it is still marked as active this
                    // might happen, if some thread has been added to the
                    // scheduler queue already but the state has not been reset
                    // yet
                    auto priority = thrdptr->get_priority();
                    scheduler.SchedulingPolicy::schedule_thread(HPX_MOVE(thrd),
                        threads::thread_schedule_hint(
                            static_cast<std::int16_t>(num_thread)),
                        priority != threads::thread_priority::bound, priority);

                    scheduler.SchedulingPolicy::do_some_work(num_thread);
                }

                // Remove the mapping from thread_map_ if HPX thread is deleted
                // or terminated, this will delete the HPX thread.
                if (HPX_LIKELY(state_val == thread_schedule_state::deleted ||
                        state_val == thread_schedule_state::terminated))
                {
                    thrd = thread_id_type();
                }
            }

            // if nothing else has to be done either wait or terminate
            else
            {
                ++idle_loop_count;

                // a scheduler that converts no threads may leave added as it
                // was (background_scheduler): this round then counts as empty
                added = 0;
                next_thrd = thread_id_ref_type();
                if (scheduler.wait_or_add_new(num_thread, running,
                        idle_loop_count, enable_stealing_staged, added,
                        &next_thrd))
                {
                    // Clean up terminated threads, then suspend this worker if
                    // it was asked to
                    if (scheduler.SchedulingPolicy::cleanup_terminated(
                            num_thread, true) &&
                        this_state.load(std::memory_order_relaxed) ==
                            hpx::state::pre_sleep &&
                        scheduler.SchedulingPolicy::get_queue_length(
                            num_thread) == 0)
                    {
                        hpx::tracing::os_thread_sleep(num_thread);
                        scheduler.SchedulingPolicy::suspend(num_thread);
                    }
                }
                else if (added != 0 &&
                    scheduler.has_scheduler_mode(
                        policies::scheduler_mode::fast_idle_mode, num_thread))
                {
                    // In fast idle mode a round that converted staged threads
                    // doesn't count towards the next backoff step: the work
                    // shows up in the next round (it counted 1 of the
                    // 1 + max_idle_loop_count / 1024 of an empty round when
                    // fast idle mode added that to the count instead).
                    --idle_loop_count;
                }

                // if stealing yielded a new task, run it first
                if (next_thrd != nullptr)
                {
                    continue;
                }

                // nothing to do in a pool that is stopping
                if (HPX_UNLIKELY(stopping) && added == 0 &&
                    leaving.try_to_wait(background, next_thrd, context_storage,
                        enable_stealing))
                {
                    continue;
                }

                background.step(next_thrd, context_storage,
                    policies::background_phase::idle);

                // call back into invoking context
                if (!params.inner_.empty())
                {
                    params.inner_();
                    context_storage = hpx::execution_base::this_thread::detail::
                        get_agent_storage();
                }
            }

            // something went badly wrong, give up
            if (HPX_UNLIKELY(this_state.load(std::memory_order_relaxed) ==
                    hpx::state::terminating))
            {
                break;
            }

            if (busy_loop_count > params.max_busy_loop_count_)
            {
                busy_loop_count = 0;

                // a worker that ran max_busy_loop_count threads since its
                // last busy step hands the polling role on (if it holds it);
                // finding work alone doesn't
                background.release_polling_role();

                background.step(next_thrd, context_storage,
                    policies::background_phase::busy);
            }
            // fast idle mode takes the next backoff step sooner (see
            // scheduler_base::idle_round_limit)
            else if (idle_loop_count > scheduler.idle_round_limit(num_thread,
                                           params.max_idle_loop_count_))
            {
                // call back into invoking context (out of line, in fast idle
                // mode through the budget, which chooses where the count of
                // the next run of rounds starts)
                if (std::int64_t const start = call_outer(params, scheduler,
                        num_thread, idle_loop_count, busy_loop_count);
                    start >= 0)
                {
                    idle_loop_count = start;
                    context_storage = hpx::execution_base::this_thread::detail::
                        get_agent_storage();
                }

                scheduler.SchedulingPolicy::cleanup_terminated(true);

                // idle long enough: release stacks marked as dirty when
                // their threads ended (hpx.stacks.unbind_on_reset=3); work
                // on other workers' queues stops it only if this worker may
                // steal it
                scheduler.SchedulingPolicy::release_idle_stacks(
                    num_thread, enable_stealing);

#if defined(HPX_HAVE_THREAD_IDLE_RATES)
                // Otherwise an idle worker's tfunc time moves only when its
                // next thread returns. Taken after each backoff step (a sleep
                // or a spin), the idle time shows up while the worker is idle,
                // so its idle rate goes to 10000 instead of having no data.
                idle_rate.take_snapshot();
#endif
            }

            // the registered polling functions (one load and a branch if
            // there are none)
            if (scheduler.custom_polling_function() ==
                policies::detail::polling_status::busy)
            {
                idle_loop_count = 0;
            }
        }
    }
}    // namespace hpx::threads::detail

// NOTE: This line only exists to please doxygen. Without the line doxygen
// generates incomplete xml output.
