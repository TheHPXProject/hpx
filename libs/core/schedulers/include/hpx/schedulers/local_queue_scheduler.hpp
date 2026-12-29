//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2011      Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/affinity.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/schedulers/deadlock_detection.hpp>
#include <hpx/schedulers/lockfree_queue_backends.hpp>
#include <hpx/schedulers/queue_helpers.hpp>
#include <hpx/schedulers/thread_queue.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <exception>
#include <memory>
#include <mutex>
#include <string_view>
#include <type_traits>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

///////////////////////////////////////////////////////////////////////////////
namespace hpx::threads::policies {

    ///////////////////////////////////////////////////////////////////////////
#if defined(HPX_HAVE_CXX11_STD_ATOMIC_128BIT)
    HPX_CXX_CORE_EXPORT using default_local_queue_scheduler_terminated_queue =
        lockfree_lifo;
#else
    HPX_CXX_CORE_EXPORT using default_local_queue_scheduler_terminated_queue =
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
            default_local_queue_scheduler_terminated_queue>
    class local_queue_scheduler : public scheduler_base
    {
    public:
        using has_periodic_maintenance = std::false_type;

        using thread_queue_type = thread_queue<Mutex, PendingQueuing,
            StagedQueuing, TerminatedQueuing>;

        struct init_parameter
        {
            init_parameter(std::size_t num_queues,
                detail::affinity_data const& affinity_data,
                thread_queue_init_parameters const& thread_queue_init =
                    thread_queue_init_parameters{},
                char const* description = "local_queue_scheduler",
                numa_sensitive_mode numa_sensitive =
                    numa_sensitive_mode::boundary)
              : num_queues_(num_queues)
              , thread_queue_init_(thread_queue_init)
              , affinity_data_(affinity_data)
              , description_(description)
              , numa_sensitive_(numa_sensitive)
            {
            }

            init_parameter(std::size_t num_queues,
                detail::affinity_data const& affinity_data,
                char const* description)
              : num_queues_(num_queues)
              , affinity_data_(affinity_data)
              , description_(description)
              , numa_sensitive_(numa_sensitive_mode::boundary)
            {
            }

            std::size_t num_queues_;
            thread_queue_init_parameters thread_queue_init_;
            detail::affinity_data const& affinity_data_;
            char const* description_;
            numa_sensitive_mode numa_sensitive_;
        };
        using init_parameter_type = init_parameter;

        explicit local_queue_scheduler(init_parameter_type const& init,
            bool deferred_initialization = true)
          : scheduler_base(
                init.num_queues_, init.description_, init.thread_queue_init_)
          , queues_(init.num_queues_)
          , curr_queue_(0)
          , affinity_data_(init.affinity_data_)
          , numa_sensitive_(init.numa_sensitive_)
          , numa_domain_masks_(
                init.num_queues_, create_topology().get_machine_affinity_mask())
          , outside_numa_domain_masks_(
                init.num_queues_, create_topology().get_machine_affinity_mask())
        {
#if !defined(HPX_NATIVE_MIC)    // we know that the MIC has one NUMA domain only
            resize(steals_in_numa_domain_,
                static_cast<std::size_t>(threads::hardware_concurrency()));
            resize(steals_outside_numa_domain_,
                static_cast<std::size_t>(threads::hardware_concurrency()));
#endif
            if (!deferred_initialization)
            {
                HPX_ASSERT(init.num_queues_ != 0);
                for (std::size_t i = 0; i < init.num_queues_; ++i)
                    queues_[i] = new thread_queue_type(thread_queue_init_);
            }
        }

        local_queue_scheduler(local_queue_scheduler const&) = delete;
        local_queue_scheduler(local_queue_scheduler&&) = delete;
        local_queue_scheduler& operator=(local_queue_scheduler const&) = delete;
        local_queue_scheduler& operator=(local_queue_scheduler&&) = delete;

        ~local_queue_scheduler() override
        {
            for (std::size_t i = 0; i != queues_.size(); ++i)
                delete queues_[i];
        }

        static std::string_view get_scheduler_name()
        {
            return "local_queue_scheduler";
        }

#ifdef HPX_HAVE_THREAD_CREATION_AND_CLEANUP_RATES
        std::uint64_t get_creation_time(bool reset) override
        {
            std::uint64_t time = 0;

            for (std::size_t i = 0; i != queues_.size(); ++i)
                time += queues_[i]->get_creation_time(reset);

            return time;
        }

        std::uint64_t get_cleanup_time(bool reset) override
        {
            std::uint64_t time = 0;

            for (std::size_t i = 0; i != queues_.size(); ++i)
                time += queues_[i]->get_cleanup_time(reset);

            return time;
        }
#endif

#ifdef HPX_HAVE_THREAD_STEALING_COUNTS
        std::int64_t get_num_pending_misses(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t num_pending_misses = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != queues_.size(); ++i)
                    num_pending_misses +=
                        queues_[i]->get_num_pending_misses(reset);

                return num_pending_misses;
            }

            num_pending_misses +=
                queues_[num_thread]->get_num_pending_misses(reset);
            return num_pending_misses;
        }

        std::int64_t get_num_pending_accesses(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t num_pending_accesses = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != queues_.size(); ++i)
                    num_pending_accesses +=
                        queues_[i]->get_num_pending_accesses(reset);

                return num_pending_accesses;
            }

            num_pending_accesses +=
                queues_[num_thread]->get_num_pending_accesses(reset);
            return num_pending_accesses;
        }

        std::int64_t get_num_stolen_from_pending(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t num_stolen_threads = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != queues_.size(); ++i)
                    num_stolen_threads +=
                        queues_[i]->get_num_stolen_from_pending(reset);
                return num_stolen_threads;
            }

            num_stolen_threads +=
                queues_[num_thread]->get_num_stolen_from_pending(reset);
            return num_stolen_threads;
        }

        std::int64_t get_num_stolen_to_pending(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t num_stolen_threads = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != queues_.size(); ++i)
                    num_stolen_threads +=
                        queues_[i]->get_num_stolen_to_pending(reset);
                return num_stolen_threads;
            }

            num_stolen_threads +=
                queues_[num_thread]->get_num_stolen_to_pending(reset);
            return num_stolen_threads;
        }

        std::int64_t get_num_stolen_from_staged(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t num_stolen_threads = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != queues_.size(); ++i)
                    num_stolen_threads +=
                        queues_[i]->get_num_stolen_from_staged(reset);
                return num_stolen_threads;
            }

            num_stolen_threads +=
                queues_[num_thread]->get_num_stolen_from_staged(reset);
            return num_stolen_threads;
        }

        std::int64_t get_num_stolen_to_staged(
            std::size_t num_thread, bool reset) override
        {
            std::int64_t num_stolen_threads = 0;
            if (num_thread == std::size_t(-1))
            {
                for (std::size_t i = 0; i != queues_.size(); ++i)
                    num_stolen_threads +=
                        queues_[i]->get_num_stolen_to_staged(reset);
                return num_stolen_threads;
            }

            num_stolen_threads +=
                queues_[num_thread]->get_num_stolen_to_staged(reset);
            return num_stolen_threads;
        }
#endif

#if defined(HPX_HAVE_THREAD_CUMULATIVE_COUNTS)
        std::int64_t get_num_stack_allocations(
            std::size_t num_thread, bool reset) override
        {
            return sum_queue_counts(num_thread, [reset](thread_queue_type& q) {
                return q.get_num_stack_allocations(reset);
            });
        }

        std::int64_t get_num_stack_cache_overflows(
            std::size_t num_thread, bool reset) override
        {
            return sum_queue_counts(num_thread, [reset](thread_queue_type& q) {
                return q.get_num_stack_cache_overflows(reset);
            });
        }

    private:
        // Each worker has exactly one queue, which no other worker's count
        // includes. -1 means all queues.
        template <typename F>
        std::int64_t sum_queue_counts(std::size_t num_thread, F&& f)
        {
            if (num_thread != static_cast<std::size_t>(-1))
                return f(*queues_[num_thread]);

            std::int64_t result = 0;
            for (std::size_t i = 0; i != queues_.size(); ++i)
                result += f(*queues_[i]);
            return result;
        }

    public:
#endif

        ///////////////////////////////////////////////////////////////////////
        void abort_all_suspended_threads() override
        {
            for (std::size_t i = 0; i != queues_.size(); ++i)
                queues_[i]->abort_all_suspended_threads();
        }

        ///////////////////////////////////////////////////////////////////////
        bool cleanup_terminated(bool delete_all) override
        {
            bool empty = true;
            for (std::size_t i = 0; i != queues_.size(); ++i)
                empty = queues_[i]->cleanup_terminated(delete_all) && empty;

            return empty;
        }

        bool cleanup_terminated(
            std::size_t num_thread, bool delete_all) override
        {
            return queues_[num_thread]->cleanup_terminated(delete_all);
        }

        std::size_t release_dirty_stacks(
            std::size_t num_thread, std::size_t max_count) override
        {
            return queues_[num_thread]->release_dirty_stacks(max_count);
        }

        ///////////////////////////////////////////////////////////////////////
        // create a new thread and schedule it if the initial state is equal to
        // pending
        void create_thread(thread_init_data& data, thread_id_ref_type* id,
            error_code& ec) override
        {
            std::size_t num_thread = select_target_thread(data.schedulehint);

            num_thread = select_active_pu(num_thread);

            HPX_ASSERT(num_thread < queues_.size());
            queues_[num_thread]->create_thread(data, id, ec);

            LTM_(debug)
                .format("local_queue_scheduler::create_thread: pool({}), "
                        "scheduler({}), worker_thread({}), thread({})",
                    *this->get_parent_pool(), *this, num_thread,
                    id ? *id : invalid_thread_id)
#ifdef HPX_HAVE_THREAD_DESCRIPTION
                .format(", description({})", data.description)
#endif
                ;
        }

        // Return the next thread to be executed, return false if none is
        // available
        bool get_next_thread(std::size_t num_thread, bool running,
            threads::thread_id_ref_type& thrd, bool enable_stealing)
        {
            std::size_t const queues_size = queues_.size();

            {
                HPX_ASSERT(num_thread < queues_size);

                thread_queue_type* q = queues_[num_thread];
                bool const result = q->get_next_thread(thrd);

                q->increment_num_pending_accesses();
                if (result)
                    return true;
                q->increment_num_pending_misses();

                // Give up, we should have work to convert.
                if (q->get_staged_queue_length(std::memory_order_relaxed) != 0)
                {
                    return false;
                }
            }

            if (!running || !enable_stealing)
            {
                return false;
            }

            bool const numa_stealing = has_scheduler_mode(
                policies::scheduler_mode::enable_stealing_numa, num_thread);
            // steal work items: first try to steal from other cores in
            // the same NUMA node
            std::size_t const pu_number = affinity_data_.get_pu_num(
                local_to_global_thread_index(num_thread));

            // we know that the MIC has one NUMA domain only
#if !defined(HPX_NATIVE_MIC)
            if (test(steals_in_numa_domain_, pu_number))    //-V600 //-V111
#endif
            {
                mask_cref_type this_numa_domain =
                    numa_domain_masks_[num_thread];

                // steal thread from other queue
                for (std::size_t i = 1; i != queues_size; ++i)
                {
                    // FIXME: Do a better job here.
                    std::size_t const idx = (i + num_thread) % queues_size;

                    HPX_ASSERT(idx != num_thread);

                    if (std::size_t const pu_num = affinity_data_.get_pu_num(
                            local_to_global_thread_index(idx));
                        !test(this_numa_domain,
                            pu_num))    //-V560 //-V600 //-V111
                    {
                        continue;
                    }

                    thread_queue_type* q = queues_[idx];
                    if (q->get_next_thread(thrd, running))
                    {
                        q->increment_num_stolen_from_pending();
                        queues_[num_thread]->increment_num_stolen_to_pending();
                        return true;
                    }
                }
            }

            // we know that the MIC has one NUMA domain only)
#if !defined(HPX_NATIVE_MIC)
            // if nothing found, ask everybody else
            if (numa_stealing &&
                numa_sensitive_ != numa_sensitive_mode::strict &&
                test(steals_outside_numa_domain_,
                    pu_number))    //-V600 //-V111
            {
                mask_cref_type numa_domain =
                    outside_numa_domain_masks_[num_thread];

                // steal thread from other queue
                for (std::size_t i = 1; i != queues_size; ++i)
                {
                    // FIXME: Do a better job here.
                    std::size_t const idx = (i + num_thread) % queues_size;

                    HPX_ASSERT(idx != num_thread);

                    std::size_t const pu_num = affinity_data_.get_pu_num(
                        local_to_global_thread_index(idx));
                    if (!test(numa_domain,
                            pu_num))    //-V560 //-V600 //-V111
                        continue;

                    thread_queue_type* q = queues_[idx];
                    if (q->get_next_thread(thrd, running))
                    {
                        q->increment_num_stolen_from_pending();
                        queues_[num_thread]->increment_num_stolen_to_pending();
                        return true;
                    }
                }
            }
#endif

            return false;
        }

        // Schedule the passed thread
        void schedule_thread(threads::thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint, bool allow_fallback,
            thread_priority /* priority */ = thread_priority::default_) override
        {
            if (schedulehint.mode() != thread_schedule_hint_mode::thread)
            {
                allow_fallback = false;
            }

            std::size_t num_thread = select_target_thread(schedulehint);
            num_thread = select_active_pu(num_thread, allow_fallback);

            HPX_ASSERT(get_thread_id_data(thrd)->get_scheduler_base() == this);

            HPX_ASSERT(num_thread < queues_.size());

            LTM_(debug).format("local_queue_scheduler::schedule_thread: "
                               "pool({}), scheduler({}), worker_thread({}), "
                               "thread({}), description({})",
                *this->get_parent_pool(), *this, num_thread,
                get_thread_id_data(thrd)->get_thread_id(),
                get_thread_id_data(thrd)->get_description());

            queues_[num_thread]->schedule_thread(thrd);
        }

        void schedule_thread_last(threads::thread_id_ref_type thrd,
            threads::thread_schedule_hint schedulehint, bool allow_fallback,
            thread_priority /* priority */ = thread_priority::default_) override
        {
            if (schedulehint.mode() != thread_schedule_hint_mode::thread)
            {
                allow_fallback = false;
            }

            std::size_t num_thread = select_target_thread(schedulehint);
            num_thread = select_active_pu(num_thread, allow_fallback);

            HPX_ASSERT(get_thread_id_data(thrd)->get_scheduler_base() == this);

            HPX_ASSERT(num_thread < queues_.size());
            queues_[num_thread]->schedule_thread(thrd, true);
        }

        // Destroy the passed thread as it has been terminated
        void destroy_thread(threads::thread_data* thrd) override
        {
            HPX_ASSERT(thrd->get_scheduler_base() == this);
            thrd->get_queue<thread_queue_type>().destroy_thread(thrd);
        }

        ///////////////////////////////////////////////////////////////////////
        // This returns the current length of the queues (work items and new items)
        std::int64_t get_queue_length(std::size_t num_thread) const override
        {
            // Return queue length of one specific queue.
            std::int64_t count = 0;
            if (static_cast<std::size_t>(-1) != num_thread)
            {
                HPX_ASSERT(num_thread < queues_.size());

                return queues_[num_thread]->get_queue_length();
            }

            for (std::size_t i = 0; i != queues_.size(); ++i)
                count += queues_[i]->get_queue_length();

            return count;
        }

        // Is there work the given worker could take: in its own queue and,
        // if it may steal, in the queues of the NUMA domains it steals from
        // (see get_next_thread) that hold at least the stealing minima.
        bool has_work_for(
            std::size_t const num_thread, bool const may_steal) const override
        {
            std::size_t const queues_size = queues_.size();
            HPX_ASSERT(num_thread < queues_size);

            if (queues_[num_thread]->get_queue_length() != 0)
                return true;

            if (!may_steal)
                return false;

            auto const has_work_in = [&](mask_cref_type domain) {
                for (std::size_t i = 1; i != queues_size; ++i)
                {
                    std::size_t const idx = (i + num_thread) % queues_size;
                    if (test(domain, affinity_data_.get_pu_num(idx)) &&
                        queues_[idx]->has_stealable_work())
                    {
                        return true;
                    }
                }
                return false;
            };

            std::size_t const pu_number = affinity_data_.get_pu_num(num_thread);

#if !defined(HPX_NATIVE_MIC)
            if (test(steals_in_numa_domain_, pu_number))    //-V600 //-V111
#endif
            {
                if (has_work_in(numa_domain_masks_[num_thread]))
                    return true;
            }

#if !defined(HPX_NATIVE_MIC)
            if (has_scheduler_mode(
                    policies::scheduler_mode::enable_stealing_numa,
                    num_thread) &&
                numa_sensitive_ != numa_sensitive_mode::strict &&
                test(steals_outside_numa_domain_, pu_number))    //-V600 //-V111
            {
                return has_work_in(outside_numa_domain_masks_[num_thread]);
            }
#endif
            return false;
        }

        ///////////////////////////////////////////////////////////////////////
        // Queries the current thread count of the queues.
        std::int64_t get_thread_count(
            thread_schedule_state state = thread_schedule_state::unknown,
            thread_priority priority = thread_priority::default_,
            std::size_t num_thread = static_cast<std::size_t>(-1),
            bool /* reset */ = false) const override
        {
            // Return thread count of one specific queue.
            std::int64_t count = 0;
            if (static_cast<std::size_t>(-1) != num_thread)
            {
                HPX_ASSERT(num_thread < queues_.size());

                switch (priority)
                {
                case thread_priority::default_:
                case thread_priority::low:
                case thread_priority::initially_bound:
                case thread_priority::bound:
                case thread_priority::normal:
                case thread_priority::boost:
                case thread_priority::high:
                    [[fallthrough]];
                case thread_priority::high_recursive:
                    return queues_[num_thread]->get_thread_count(state);

                default:
                    [[fallthrough]];
                case thread_priority::unknown:
                {
                    HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                        "local_queue_scheduler::get_thread_count",
                        "unknown thread priority value "
                        "(thread_priority::unknown)");
                }
                }
            }

            // Return the cumulative count for all queues.
            switch (priority)
            {
            case thread_priority::default_:
            case thread_priority::low:
            case thread_priority::initially_bound:
            case thread_priority::bound:
            case thread_priority::normal:
            case thread_priority::boost:
            case thread_priority::high:
                [[fallthrough]];
            case thread_priority::high_recursive:
            {
                for (std::size_t i = 0; i != queues_.size(); ++i)
                    count += queues_[i]->get_thread_count(state);
                break;
            }

            default:
                [[fallthrough]];
            case thread_priority::unknown:
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_parameter,
                    "local_queue_scheduler::get_thread_count",
                    "unknown thread priority value "
                    "(thread_priority::unknown)");
            }
            }
            return count;
        }

        // Queries whether a given core is idle
        bool is_core_idle(std::size_t num_thread) const override
        {
            return queues_[num_thread]->get_queue_length() == 0;
        }

        ///////////////////////////////////////////////////////////////////////
        // Enumerate matching threads from all queues
        bool enumerate_threads(hpx::function<bool(thread_id_type)> const& f,
            thread_schedule_state state =
                thread_schedule_state::unknown) const override
        {
            bool result = true;
            for (std::size_t i = 0; i != queues_.size(); ++i)
            {
                result = result && queues_[i]->enumerate_threads(f, state);
            }
            return result;
        }

#ifdef HPX_HAVE_THREAD_QUEUE_WAITTIME
        ///////////////////////////////////////////////////////////////////////
        // Queries the current average thread wait time of the queues.
        std::int64_t get_average_thread_wait_time(
            std::size_t num_thread = std::size_t(-1)) const override
        {
            // Return average thread wait time of one specific queue.
            std::uint64_t wait_time = 0;
            std::uint64_t count = 0;
            if (std::size_t(-1) != num_thread)
            {
                HPX_ASSERT(num_thread < queues_.size());

                wait_time +=
                    queues_[num_thread]->get_average_thread_wait_time();
                return wait_time / (count + 1);
            }

            for (std::size_t i = 0; i != queues_.size(); ++i)
            {
                wait_time += queues_[i]->get_average_thread_wait_time();
                ++count;
            }

            return wait_time / (count + 1);
        }

        ///////////////////////////////////////////////////////////////////////
        // Queries the current average task wait time of the queues.
        std::int64_t get_average_task_wait_time(
            std::size_t num_thread = std::size_t(-1)) const override
        {
            // Return average task wait time of one specific queue.
            std::uint64_t wait_time = 0;
            std::uint64_t count = 0;
            if (std::size_t(-1) != num_thread)
            {
                HPX_ASSERT(num_thread < queues_.size());

                wait_time += queues_[num_thread]->get_average_task_wait_time();
                return wait_time / (count + 1);
            }

            for (std::size_t i = 0; i != queues_.size(); ++i)
            {
                wait_time += queues_[i]->get_average_task_wait_time();
                ++count;
            }

            return wait_time / (count + 1);
        }
#endif

        // This is a function which gets called periodically by the thread
        // manager to allow for maintenance tasks to be executed in the
        // scheduler. Returns true if the OS thread calling this function has to
        // be terminated (i.e. no more work has to be done).
        bool wait_or_add_new(std::size_t num_thread, bool running,
            std::int64_t& idle_loop_count, bool enable_stealing,
            std::size_t& added, thread_id_ref_type* = nullptr)
        {
            std::size_t const queues_size = queues_.size();
            HPX_ASSERT(num_thread < queues_.size());

            added = 0;

            bool result = true;

            result =
                queues_[num_thread]->wait_or_add_new(running, added) && result;
            if (0 != added)
                return result;

            // Check if we have been disabled
            if (!running)
            {
                return true;
            }

            // limited or no stealing across domains
            bool const numa_stealing = enable_stealing &&
                has_scheduler_mode(
                    policies::scheduler_mode::enable_stealing_numa, num_thread);
            // steal work items: first try to steal from other cores in the
            // same NUMA node
            std::size_t const pu_number = affinity_data_.get_pu_num(
                local_to_global_thread_index(num_thread));

            // we know that the MIC has one NUMA domain only
            if (enable_stealing
#if !defined(HPX_NATIVE_MIC)
                && test(steals_in_numa_domain_, pu_number)    //-V600 //-V111
#endif
            )
            {
                mask_cref_type numa_domain_mask =
                    numa_domain_masks_[num_thread];
                for (std::size_t i = 1; i != queues_size; ++i)
                {
                    // FIXME: Do a better job here.
                    std::size_t const idx = (i + num_thread) % queues_size;

                    HPX_ASSERT(idx != num_thread);

                    if (!test(numa_domain_mask,
                            affinity_data_.get_pu_num(
                                local_to_global_thread_index(idx))))    //-V600
                    {
                        continue;
                    }
                    result = queues_[num_thread]->wait_or_add_new(
                                 running, added, queues_[idx]) &&
                        result;
                    if (0 != added)
                    {
                        queues_[idx]->increment_num_stolen_from_staged(added);
                        queues_[num_thread]->increment_num_stolen_to_staged(
                            added);
                        return result;
                    }
                }
            }

            // we know that the MIC has one NUMA domain only)
#if !defined(HPX_NATIVE_MIC)
            // if nothing found, ask everybody else
            if (numa_stealing &&
                numa_sensitive_ != numa_sensitive_mode::strict &&
                test(steals_outside_numa_domain_,
                    pu_number))    //-V600 //-V111
            {
                mask_cref_type numa_domain_mask =
                    outside_numa_domain_masks_[num_thread];
                for (std::size_t i = 1; i != queues_size; ++i)
                {
                    // FIXME: Do a better job here.
                    std::size_t const idx = (i + num_thread) % queues_size;

                    HPX_ASSERT(idx != num_thread);

                    if (!test(numa_domain_mask,
                            affinity_data_.get_pu_num(
                                local_to_global_thread_index(idx))))    //-V600
                    {
                        continue;
                    }

                    result = queues_[num_thread]->wait_or_add_new(
                                 running, added, queues_[idx]) &&
                        result;
                    if (0 != added)
                    {
                        queues_[idx]->increment_num_stolen_from_staged(added);
                        queues_[num_thread]->increment_num_stolen_to_staged(
                            added);
                        return result;
                    }
                }
            }
#endif

#ifdef HPX_HAVE_THREAD_MINIMAL_DEADLOCK_DETECTION
            // no new work is available, are we deadlocked?
            if (HPX_UNLIKELY(get_minimal_deadlock_detection_enabled() &&
                    LHPX_ENABLED(error)))
            {
                bool suspended_only = true;

                for (std::size_t i = 0; suspended_only && i != queues_.size();
                    ++i)
                {
                    suspended_only = queues_[i]->dump_suspended_threads(
                        i, idle_loop_count, running);
                }

                if (HPX_UNLIKELY(suspended_only))
                {
                    LTM_(warning).format(
                        "pool({}), scheduler({}), queue({}): no new work "
                        "available, are we deadlocked?",
                        *this->get_parent_pool(), *this, num_thread);
                }
            }
#else
            HPX_UNUSED(idle_loop_count);
#endif

            return result;
        }

        // Called by the scheduling loop of the last worker to leave during
        // shutdown while it takes over the work left (see scheduling_loop).
        // Stealing may not reach the workers of other NUMA domains: move the
        // work left on the queues of workers that have left their scheduling
        // loop to the queue of this worker. This returns true if any work was
        // moved.
        bool take_over_work(std::size_t num_thread)
        {
            HPX_ASSERT(num_thread < queues_.size());

            std::size_t added = 0;
            thread_queue_type* this_queue = queues_[num_thread];
            for (std::size_t i = 0; i != queues_.size(); ++i)
            {
                if (i == num_thread ||
                    this->get_state(i).load(std::memory_order_relaxed) !=
                        hpx::state::stopped)
                {
                    continue;
                }

                // staged threads (running == false skips the minimum)
                thread_queue_type* q = queues_[i];
                this_queue->wait_or_add_new(false, added, q, true);

                // pending threads
                while (true)
                {
                    thread_id_ref_type thrd;
                    if (!q->get_next_thread(thrd, false, true))
                        break;
                    this_queue->schedule_thread(HPX_MOVE(thrd), true);
                    ++added;
                }
            }
            return added != 0;
        }

        ///////////////////////////////////////////////////////////////////////
        void on_start_thread(std::size_t num_thread) override
        {
            hpx::threads::detail::set_local_thread_num_tss(num_thread);
            hpx::threads::detail::set_thread_pool_num_tss(
                parent_pool_->get_pool_id().index());

            if (nullptr == queues_[num_thread])
            {
                queues_[num_thread] = new thread_queue_type(thread_queue_init_);
            }

            queues_[num_thread]->on_start_thread(num_thread);

            auto const& topo = create_topology();

            // pre-calculate certain constants for the given thread number
            detail::init_numa_domain_routing(numa_routing_, queues_.size(),
                affinity_data_, [this](std::size_t i) {
                    return local_to_global_thread_index(i);
                });

            std::size_t const num_pu = affinity_data_.get_pu_num(
                local_to_global_thread_index(num_thread));
            mask_cref_type machine_mask = topo.get_machine_affinity_mask();
            mask_cref_type core_mask = topo.get_thread_affinity_mask(num_pu);
            mask_cref_type node_mask = topo.get_numa_node_affinity_mask(num_pu);

            if (any(core_mask) && any(node_mask))
            {
#if !defined(HPX_NATIVE_MIC)    // we know that the MIC has one NUMA domain only
                {
                    std::lock_guard<Mutex> l(steals_mtx_);
                    set(steals_in_numa_domain_, num_pu);
                }
#endif
                numa_domain_masks_[num_thread] = node_mask;
            }

            // we allow the thread on the boundary of the NUMA domain to steal
            mask_type first_mask = mask_type();
            resize(first_mask, mask_size(core_mask));

            std::size_t const first = find_first(node_mask);
            if (first != static_cast<std::size_t>(-1))
                set(first_mask, first);
            else
                first_mask = core_mask;

            if (has_scheduler_mode(
                    policies::scheduler_mode::enable_stealing_numa, num_thread))
            {
                std::size_t num_nodes = topo.get_number_of_numa_nodes();
                if (num_nodes == 0)
                    num_nodes = 1;

                auto const remote_domains = detail::get_numa_stealing_domains(
                    numa_sensitive_, topo.get_numa_node_number(num_pu),
                    num_nodes, any(first_mask & core_mask),
                    [&topo](std::size_t from, std::size_t to) {
                        return topo.get_numa_distance(from, to);
                    });

                if (remote_domains.empty())
                    return;

#if !defined(HPX_NATIVE_MIC)    // we know that the MIC has one NUMA domain only
                {
                    std::lock_guard<Mutex> l(steals_mtx_);
                    set(steals_outside_numa_domain_, num_pu);
                }
#endif
                mask_type outside_numa_domain_mask = mask_type();
                resize(outside_numa_domain_mask, mask_size(machine_mask));
                for (std::size_t domain : remote_domains)
                {
                    outside_numa_domain_mask |=
                        topo.init_numa_node_affinity_mask_from_numa_node(
                            domain);
                }
                outside_numa_domain_masks_[num_thread] =
                    outside_numa_domain_mask & machine_mask;
            }
        }

        void on_stop_thread(std::size_t num_thread) override
        {
            if (num_thread < queues_.size())
            {
                queues_[num_thread]->on_stop_thread(num_thread);
            }
        }

        void on_error(
            std::size_t num_thread, std::exception_ptr const& e) override
        {
            if (num_thread < queues_.size())
            {
                queues_[num_thread]->on_error(num_thread, e);
            }
        }

    protected:
        std::size_t select_target_thread(
            threads::thread_schedule_hint const& schedulehint)
        {
            std::size_t const queue_size = queues_.size();
            std::size_t num_thread = static_cast<std::size_t>(-1);

            if (schedulehint.mode() == thread_schedule_hint_mode::thread)
            {
                if (schedulehint.hint >= 0)
                {
                    num_thread = static_cast<std::size_t>(schedulehint.hint);
                }
            }
            else if (schedulehint.mode() == thread_schedule_hint_mode::numa)
            {
                // Note: unlike local_priority_queue_scheduler, this does not
                // search for an active worker within the domain, so with
                // elasticity a suspended worker can send the thread elsewhere.
                num_thread = detail::select_numa_domain_worker(
                    numa_routing_, schedulehint.hint);
            }

            if (static_cast<std::size_t>(-1) == num_thread)
            {
                num_thread = curr_queue_++ % queue_size;
            }
            else if (num_thread >= queue_size)
            {
                num_thread %= queue_size;
            }
            return num_thread;
        }

        std::vector<thread_queue_type*> queues_;
        // Round-robin counter for threads created without a placement hint.
        // It is written by every spawning thread; keep it on its own cache
        // line, away from the read-mostly members below.
        util::cache_aligned_data_derived<std::atomic<std::size_t>> curr_queue_;

        detail::affinity_data const& affinity_data_;
        numa_sensitive_mode const numa_sensitive_;

#if !defined(HPX_NATIVE_MIC)    // we know that the MIC has one NUMA domain only
        // The workers of a pool start concurrently and share these masks.
        Mutex steals_mtx_;
        mask_type steals_in_numa_domain_ = mask_type();
        mask_type steals_outside_numa_domain_ = mask_type();
#endif
        std::vector<mask_type> numa_domain_masks_;
        std::vector<mask_type> outside_numa_domain_masks_;
        detail::numa_domain_routing numa_routing_;
    };
}    // namespace hpx::threads::policies

#include <hpx/config/warnings_suffix.hpp>
