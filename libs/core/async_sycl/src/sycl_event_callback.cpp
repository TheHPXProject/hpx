//  Copyright (c) 2022 Gregor Daiss
//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

//
// This file is very similar to its CUDA counterpart (cuda_event_callback.cpp)
// as it serves the same purpose: implementing the polling of events.  However,
// there are some differences due to hipsycl: We need to keep the SYCL runtime
// alive while we run the polling. Furthermore we need to flush the SYCL dag to
// avoid deadlocks (as hipsycl is lazy and may only start kernels once the
// results are requested)
//
// hpxinspect:noascii
//
#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

#include <hpx/async_sycl/detail/sycl_event_callback.hpp>
#include <hpx/async_sycl/sycl_polling_helper.hpp>
#ifndef __SYCL_DEVICE_ONLY__

namespace hpx { namespace sycl { namespace experimental { namespace detail {

    // this code runs on a std::thread, but we will use a spinlock
    // as we never suspend - only ever try_lock, or exit
    using mutex_type = hpx::spinlock;
    mutex_type& get_vector_mtx()
    {
        static mutex_type vector_mtx;
        return vector_mtx;
    }

#if defined(HPX_DEBUG)
    std::atomic<std::size_t>& get_register_polling_count()
    {
        static std::atomic<std::size_t> register_polling_count{0};
        return register_polling_count;
    }
#endif

    // This default queue serves the purpose of keeping the SYCL runtime alive
    // while the event polling is activated. Without it, each time we create a
    // temporary SYCL event might re-initialize the entire SYCL runtime at
    // heavy cost (as observed with hipsycl) The optional is set when polling
    // is enabled (see ensure_polling) and reset when the runtime stops. For
    // hipsycl, it further serves the purpose of flushing the DAG, preventing
    // deadlocks from lazy kernel invocation.
    std::optional<::sycl::queue>& get_default_queue()
    {
        static std::optional<::sycl::queue> default_queue;
        return default_queue;
    }
    // Default queue is protected by this mutex, setting and resetting it need
    // a unique_lock, however, for merely flushing the runtime dag, a shared_lock
    // should suffice
    using sycl_default_queue_mutex_type = hpx::shared_mutex;
    sycl_default_queue_mutex_type& get_default_queue_mtx()
    {
        static sycl_default_queue_mutex_type queue_mtx;
        return queue_mtx;
    }

    // -------------------------------------------------------------
    /// Holds a SYCL event and a callback. The callback is intended to be
    /// called when the event is ready.
    struct event_callback
    {
        ::sycl::event event;
        event_callback_function_type f;
    };

    // -------------------------------------------------------------
    /// Event_callbacks are added using a concurrent queue
    using event_callback_queue_type =
        concurrency::ConcurrentQueue<event_callback>;
    /// Event_callbacks stored in a callback vector for later checking
    using event_callback_vector_type = std::vector<event_callback>;
    /// Access to (static) event callback vector containing unfinished events
    event_callback_vector_type& get_event_callback_vector()
    {
        static event_callback_vector_type event_callback_vector;
        return event_callback_vector;
    }

    /// Access to (static) event callback queue containing unfinished events
    event_callback_queue_type& get_event_callback_queue()
    {
        static event_callback_queue_type event_callback_queue;
        return event_callback_queue;
    }

    /// Get the rough number of events (required by get_work_count()
    /// functionality)
    std::size_t get_number_of_enqueued_events()
    {
        return get_event_callback_queue().size_approx();
    }

    /// Get the number of events (required by get_work_count() functionality)
    std::size_t get_number_of_active_events()
    {
        return get_event_callback_vector().size();
    }
    /// Add event_callback into queue for checking
    void add_to_event_callback_queue(event_callback&& continuation)
    {
        get_event_callback_queue().enqueue(HPX_MOVE(continuation));
    }
    // In case event_callback was not done when exiting the queue
    // it will be added to the vector using this method for later checking
    void add_to_event_callback_vector(event_callback&& continuation)
    {
        get_event_callback_vector().push_back(HPX_MOVE(continuation));
    }

    // -------------------------------------------------------------
    // Functions to add event_callbacks to the event_callback queue Either
    // using a dummy kernel within the SYCL command queue (to get a sycl event)
    // or by supplying a SYCL event directly

    // Adds an event callback directly for a given event
    // (event needs to be from the queue in question when using hipsycl)
    void ensure_polling();

    void add_event_callback(
        event_callback_function_type&& f, ::sycl::event event)
    {
        ensure_polling();

        detail::add_to_event_callback_queue(event_callback{event, HPX_MOVE(f)});

#if defined(__HIPSYCL__)
        // See https://github.com/illuhad/hipSYCL/issues/599 for why we need to
        // flush See https://github.com/illuhad/hipSYCL/pull/749 for API
        // change:
        //
        // The latter PR also dictates our minimal required hipsycl version.
        //
        // We COULD support older hipsycl version by using an API switch
        // depending on the hipsycl version but since we do not need to support
        // any old SYCL code I do not see a reason for doing so.
        //
        // Note: we can get the runtime reference from any queue to flush the
        // dag -- hence, we can use the default queue that we use to keep the
        // runtime alive during polling anyways. Whilst flush_asnyc uses a
        // mutex internally already, the shared lock here merely ensures that
        // the polling cannot be disabled while we use the default queue here
        std::shared_lock<detail::sycl_default_queue_mutex_type> queue_shared_lk(
            detail::    // make sure the polling has not yet stopped
            get_default_queue_mtx());
        auto& optional_queue = get_default_queue();
        HPX_ASSERT_MSG(optional_queue.has_value(),
            "Error: Internal SYCL default queue is empty - is the SYCL polling "
            "disabled?");
        optional_queue.value()
            .get_context()
            .hipSYCL_runtime()
            ->dag()
            .flush_async();
#endif
    }

    // -------------------------------------------------------------
    // Function to be called from the scheduler: poll (checks if any event in
    // the vector/queue is done and calls its callback get_work_count (how many
    // unfinished events are left (approx)

    /// Check for completed SYCL events and call their associated callbacks.
    /** This methods tries to get the lock for the callback vector.  If
     * unsuccessful it will exit as another thread is already polling.  If
     * successful it will first check the event_callback_vector for any events
     * that are completed/finished and call their respective callbacks.
     * Afterwards the queue is checked: If an event here is done, the callback
     * will also be invoked. Otherwise the assiocated event_callback is added
     * to the callback vector to be checked a later time.
     *
     * Unlike the CUDA counterpart, no event pool is used here since we have to
     * work with the SYCL events directly returned form the SYCL runtime (as
     * there is no syclEventRecord). We have to trust in the respective SYCL
     * implementation to use an event pool internally.
     */
    hpx::threads::policies::detail::polling_status poll()
    {
        using hpx::threads::policies::detail::polling_status;

        auto& event_callback_vector = detail::get_event_callback_vector();

        // Don't poll if another thread is already polling
        std::unique_lock<hpx::sycl::experimental::detail::mutex_type> lk(
            detail::get_vector_mtx(), std::try_to_lock);
        if (!lk.owns_lock())
        {
            return polling_status::idle;
        }

        // Iterate over our list of events and see if any have completed
        event_callback_vector.erase(
            std::remove_if(event_callback_vector.begin(),
                event_callback_vector.end(),
                [&](event_callback& continuation) {
                    auto const event_status = continuation.event.get_info<
                        ::sycl::info::event::command_execution_status>();

                    if (event_status !=
                        ::sycl::info::event_command_status::complete)
                    {
                        return false;
                    }
                    continuation.f();
                    return true;
                }),
            event_callback_vector.end());

        // Check queue for completed events next
        // If not completed: Add to the event_callback vector for later checking
        detail::event_callback continuation;
        while (detail::get_event_callback_queue().try_dequeue(continuation))
        {
            auto const event_status =
                continuation.event
                    .get_info<::sycl::info::event::command_execution_status>();

            if (event_status != ::sycl::info::event_command_status::complete)
            {
                add_to_event_callback_vector(HPX_MOVE(continuation));
            }
            else
            {
                continuation.f();
            }
        }

        using hpx::threads::policies::detail::polling_status;
        return get_event_callback_vector().empty() ? polling_status::idle :
                                                     polling_status::busy;
    }

    /// Gets the number of events left in the vector (if not locked by another
    /// thread) in  addition the the approximated number of events in the queue
    std::size_t get_work_count()
    {
        std::size_t work_count = 0;
        {
            std::unique_lock<mutex_type> lk(get_vector_mtx(), std::try_to_lock);
            if (lk.owns_lock())
            {
                work_count += get_number_of_active_events();
            }
        }
        work_count += get_number_of_enqueued_events();
        return work_count;
    }

    namespace {

        // the polling function this module registers with a scheduler
        hpx::threads::policies::detail::polling_status registered_poll(
            void* /*context*/)
        {
            return hpx::sycl::experimental::detail::poll();
        }

        std::size_t registered_work_count(void* /*context*/)
        {
            return get_work_count();
        }

        constexpr hpx::threads::policies::detail::polling_function
            polling_function{&registered_poll, &registered_work_count, nullptr};
    }    // namespace

    // -------------------------------------------------------------
    /// Register SYCL event polling function with the scheduler (see
    /// scheduler_base.hpp)
    void register_polling(hpx::threads::thread_pool_base& pool)
    {
#if defined(HPX_DEBUG)
        ++get_register_polling_count();
#endif
        auto* sched = pool.get_scheduler();
        sched->add_polling_function(&polling_function);
    }

    // -------------------------------------------------------------
    /// Unregister SYCL event polling function -- only use when all kernels are
    //done
    void unregister_polling(hpx::threads::thread_pool_base& pool)
    {
#if defined(HPX_DEBUG)
        {
            std::unique_lock<hpx::sycl::experimental::detail::mutex_type> lk(
                detail::get_vector_mtx());
            bool event_queue_empty =
                get_event_callback_queue().size_approx() == 0;
            bool event_vector_empty = get_event_callback_vector().empty();
            lk.unlock();
            HPX_ASSERT_MSG(event_queue_empty,
                "SYCL event polling was disabled while there are unprocessed "
                "SYCL events. Make sure SYCL event polling is not disabled too "
                "early.");
            HPX_ASSERT_MSG(event_vector_empty,
                "SYCL event polling was disabled while there are unprocessed "
                "SYCL events. Make sure SYCL event polling is not disabled too "
                "early.");
        }
        --get_register_polling_count();
#endif
        auto* sched = pool.get_scheduler();
        sched->remove_polling_function(&polling_function);
    }

    namespace {

        inline constexpr std::size_t no_generation =
            static_cast<std::size_t>(-1);

        // Polling for the events is registered with the scheduler of one
        // thread pool, on first use (see ensure_polling): the pool
        // set_polling_pool names, else the one the configuration entry
        // hpx.sycl.polling_pool names, else the first pool. The events of all
        // threads go to the same queue, which that pool polls.
        struct polling_state
        {
            std::mutex mtx;

            // Counts the runtimes that have stopped (see on_runtime_exit) and
            // so tells the running runtime from the earlier ones. A
            // registration that overlaps the exit of a runtime is recorded for
            // that runtime, so the next runtime registers again.
            std::atomic<std::size_t> generation{0};

            // the runtime polling is registered for (the fast path of
            // ensure_polling)
            std::atomic<std::size_t> registered{no_generation};

            // under mtx: the runtime pool_name and pool belong to, the runtime
            // that calls on_runtime_exit when it stops, and whether a runtime
            // stopped before on_runtime_exit could be registered with it
            std::size_t selected = 0;
            std::size_t exit_registered = no_generation;
            bool exit_missed = false;

            std::string pool_name;    // set by set_polling_pool
            // the pool polling is registered with in the running runtime
            hpx::threads::thread_pool_base* pool = nullptr;
        };

        polling_state& get_polling_state()
        {
            static polling_state state;
            return state;
        }

        // Called when the runtime stops, under a lock of the runtime: it must
        // not take state.mtx, which is held while registering it.
        void on_runtime_exit()
        {
            get_polling_state().generation.fetch_add(
                1, std::memory_order_acq_rel);

            // no events are added any more, the default queue goes away
            std::unique_lock<sycl_default_queue_mutex_type> queue_write_lk(
                get_default_queue_mtx());
            get_default_queue().reset();
        }

        // The running runtime. Forgets the pool selected and polled while an
        // earlier runtime ran. Called with state.mtx held.
        std::size_t current_generation(polling_state& state)
        {
            // a runtime that stopped without calling on_runtime_exit is gone
            // once no runtime exists or a runtime runs that has not stopped
            if (state.exit_missed &&
                (hpx::get_runtime_ptr() == nullptr || !hpx::is_stopped()))
            {
                state.exit_missed = false;
                state.generation.fetch_add(1, std::memory_order_acq_rel);
            }

            std::size_t const g =
                state.generation.load(std::memory_order_acquire);
            if (state.selected != g)
            {
                state.pool_name.clear();
                state.pool = nullptr;
                state.selected = g;
            }
            return g;
        }

        // Make the running runtime call on_runtime_exit when it stops. Unlike
        // a shutdown function, this can be registered at any time, but a
        // runtime that has started to stop may have called its on_exit
        // functions already. Returns whether the runtime calls it. Called with
        // state.mtx held.
        bool register_exit(polling_state& state, std::size_t const g)
        {
            if (state.exit_registered == g)
            {
                return true;
            }

            // without a runtime, the next runtime registers it: a pool selected
            // before a runtime starts is used by that runtime
            if (hpx::get_runtime_ptr() == nullptr)
            {
                return false;
            }

            // a runtime that was not stopped after on_runtime_exit was
            // registered calls it: it starts to stop before it calls its
            // on_exit functions
            if (!hpx::is_stopped() && hpx::register_on_exit(&on_runtime_exit) &&
                !hpx::is_stopped())
            {
                state.exit_registered = g;
                return true;
            }

            state.exit_missed = true;
            return false;
        }

        hpx::threads::thread_pool_base& find_polling_pool(
            std::string const& pool_name)
        {
            std::string const name = !pool_name.empty() ?
                pool_name :
                hpx::get_config_entry("hpx.sycl.polling_pool", "");
            if (name.empty())
            {
                return hpx::resource::get_thread_pool(0);
            }
            return hpx::resource::get_thread_pool(name);
        }
    }    // namespace

    // Create the default queue and register polling with the pool's scheduler
    // before the first event is queued. Both stay until the runtime stops: the
    // work producing an event may outlive any scope of the application, for
    // instance hpx_main of a locality other than the first one. A runtime
    // started later on registers again.
    void ensure_polling()
    {
        auto& state = get_polling_state();
        if (state.registered.load(std::memory_order_acquire) ==
            state.generation.load(std::memory_order_acquire))
        {
            return;
        }

        std::lock_guard<std::mutex> l(state.mtx);
        std::size_t const g = current_generation(state);
        if (state.registered.load(std::memory_order_relaxed) == g)
        {
            return;
        }

        {
            std::unique_lock<sycl_default_queue_mutex_type> queue_write_lk(
                get_default_queue_mtx());
            if (!get_default_queue().has_value())
            {
                get_default_queue().emplace(::sycl::default_selector_v,
                    ::sycl::property::queue::in_order{});
            }
        }

        auto& pool = find_polling_pool(state.pool_name);
        register_polling(pool);
        state.pool = &pool;

        if (register_exit(state, g))
        {
            state.registered.store(g, std::memory_order_release);
        }
    }
}}}}    // namespace hpx::sycl::experimental::detail

namespace hpx::sycl::experimental {

    void set_polling_pool(std::string const& pool_name)
    {
        auto& state = detail::get_polling_state();
        std::lock_guard<std::mutex> l(state.mtx);
        std::size_t const g = detail::current_generation(state);
        detail::register_exit(state, g);
        state.pool_name = pool_name;

        if (state.pool == nullptr)
        {
            return;    // polling is registered on first use
        }

        // move polling to the new pool: the events queued so far are polled
        // there as well, as all of them are in the same queue
        auto& pool = detail::find_polling_pool(pool_name);
        if (&pool != state.pool)
        {
            pool.get_scheduler()->add_polling_function(
                &detail::polling_function);
            state.pool->get_scheduler()->remove_polling_function(
                &detail::polling_function);
            state.pool = &pool;
        }
    }
}    // namespace hpx::sycl::experimental
#endif
