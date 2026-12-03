//  Copyright (c) 2023 Gregor Daiss
//  Copyright (c) 2021 ETH Zurich
//  Copyright (c) 2020 John Biddiscombe
//  Copyright (c) 2016-2026 Hartmut Kaiser
//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// hpxinspect:noascii

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/async_cuda/cuda_event.hpp>
#include <hpx/async_cuda/cuda_polling_helper.hpp>
#include <hpx/async_cuda/custom_gpu_api.hpp>
#include <hpx/async_cuda/detail/cuda_debug.hpp>
#include <hpx/async_cuda/detail/cuda_event_callback.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/threading_base.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace hpx::cuda::experimental::detail {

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

    // Holds a CUDA event and a callback. The callback is intended to be called when
    // the event is ready.
    struct event_callback
    {
        cudaEvent_t event;
        event_callback_function_type f;
        int device;
    };

    using event_callback_queue_type =
        concurrency::ConcurrentQueue<event_callback>;
    using event_callback_vector_type = std::vector<event_callback>;

    event_callback_vector_type& get_event_callback_vector()
    {
        static event_callback_vector_type event_callback_vector;
        return event_callback_vector;
    }

    event_callback_queue_type& get_event_callback_queue()
    {
        static event_callback_queue_type event_callback_queue;
        return event_callback_queue;
    }

    std::size_t get_number_of_enqueued_events()
    {
        return get_event_callback_queue().size_approx();
    }

    std::size_t get_number_of_active_events()
    {
        return get_event_callback_vector().size();
    }

    void add_to_event_callback_queue(event_callback&& continuation)
    {
        HPX_ASSERT_MSG(get_register_polling_count() != 0,
            "CUDA event polling has not been enabled on any pool. Make sure "
            "that CUDA event polling is enabled on at least one thread pool.");

        get_event_callback_queue().enqueue(HPX_MOVE(continuation));

        cud_debug.debug(debug::str<>("event queued"), "event",
            debug::hex<8>(continuation.event), "enqueued events",
            debug::dec<3>(get_number_of_enqueued_events()), "active events",
            debug::dec<3>(get_number_of_active_events()));
    }

    void add_to_event_callback_vector(event_callback&& continuation)
    {
        get_event_callback_vector().push_back(HPX_MOVE(continuation));

        cud_debug.debug(
            debug::str<>("event callback moved from queue to vector"), "event",
            debug::hex<8>(continuation.event), "enqueued events",
            debug::dec<3>(get_number_of_enqueued_events()), "active events",
            debug::dec<3>(get_number_of_active_events()));
    }

    namespace {

        inline constexpr std::size_t no_generation =
            static_cast<std::size_t>(-1);

        // Polling for the events is registered with the scheduler of one
        // thread pool, on first use (see ensure_polling): the pool
        // set_polling_pool names, else the one the configuration entry
        // hpx.cuda.polling_pool names, else the first pool. The events of all
        // devices and of all threads go to the same queue, which that pool
        // polls.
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
                hpx::get_config_entry("hpx.cuda.polling_pool", "");
            if (name.empty())
            {
                return hpx::resource::get_thread_pool(0);
            }
            return hpx::resource::get_thread_pool(name);
        }

        // Register polling with the pool's scheduler before the first event
        // is queued. It stays registered for the lifetime of the runtime: the
        // work producing an event may outlive any scope of the application,
        // for instance hpx_main of a locality other than the first one. A
        // runtime started later on registers again.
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

            auto& pool = find_polling_pool(state.pool_name);
            register_polling(pool);
            state.pool = &pool;

            if (register_exit(state, g))
            {
                state.registered.store(g, std::memory_order_release);
            }
        }
    }    // namespace

    void add_event_callback(
        event_callback_function_type&& f, cudaStream_t stream, int device)
    {
        ensure_polling();

        cudaEvent_t event;
        if (!cuda_event_pool::get_event_pool().pop(event, device))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "add_event_callback", "could not get an event");
        }
        check_cuda_error(cudaEventRecord(event, stream));

        detail::add_to_event_callback_queue(
            event_callback{event, HPX_MOVE(f), device});
    }

    // Background progress function for async CUDA operations. Checks for completed
    // cudaEvent_t and calls the associated callback when ready. We first process
    // events that have been added to the vector of events, which should be
    // processed under a lock.  After that we process events that have been added to
    // the lockfree queue. If an event from the queue is not ready it is added to
    // the vector of events for later checking.
    hpx::threads::policies::detail::polling_status poll()
    {
        using hpx::threads::policies::detail::polling_status;

        auto& event_callback_vector = detail::get_event_callback_vector();

        // Don't poll if another thread is already polling
        std::unique_lock<hpx::cuda::experimental::detail::mutex_type> const lk(
            detail::get_vector_mtx(), std::try_to_lock);
        if (!lk.owns_lock())
        {
            if (cud_debug.is_enabled())
            {
                static auto poll_deb =
                    cud_debug.make_timer(1, debug::str<>("Poll - lock failed"));
                cud_debug.timed(poll_deb, "enqueued events",
                    debug::dec<3>(get_number_of_enqueued_events()),
                    "active events",
                    debug::dec<3>(get_number_of_active_events()));
            }
            return polling_status::idle;
        }

        if (cud_debug.is_enabled())
        {
            static auto poll_deb =
                cud_debug.make_timer(1, debug::str<>("Poll - lock success"));
            cud_debug.timed(poll_deb, "enqueued events",
                debug::dec<3>(get_number_of_enqueued_events()), "active events",
                debug::dec<3>(get_number_of_active_events()));
        }

        // Grab the handle to the event pool so we can return completed events
        cuda_event_pool& pool =
            hpx::cuda::experimental::cuda_event_pool::get_event_pool();

        // Iterate over our list of events and see if any have completed
        event_callback_vector.erase(
            std::remove_if(event_callback_vector.begin(),
                event_callback_vector.end(),
                [&](event_callback& continuation) {
                    cudaError_t const status =
                        cudaEventQuery(continuation.event);

                    if (status == cudaErrorNotReady)
                    {
                        return false;
                    }

                    cud_debug.debug(debug::str<>("set ready vector"), "event",
                        debug::hex<8>(continuation.event), "enqueued events",
                        debug::dec<3>(get_number_of_enqueued_events()),
                        "active events",
                        debug::dec<3>(get_number_of_active_events()));
                    continuation.f(status);
                    pool.push(
                        HPX_MOVE(continuation.event), continuation.device);
                    return true;
                }),
            event_callback_vector.end());

        detail::event_callback continuation;
        while (detail::get_event_callback_queue().try_dequeue(continuation))
        {
            cudaError_t const status = cudaEventQuery(continuation.event);

            if (status == cudaErrorNotReady)
            {
                add_to_event_callback_vector(HPX_MOVE(continuation));
            }
            else
            {
                cud_debug.debug(debug::str<>("set ready queue"), "event",
                    debug::hex<8>(continuation.event), "enqueued events",
                    debug::dec<3>(get_number_of_enqueued_events()),
                    "active events",
                    debug::dec<3>(get_number_of_active_events()));
                continuation.f(status);
                pool.push(HPX_MOVE(continuation.event), continuation.device);
            }
        }

        using hpx::threads::policies::detail::polling_status;
        return get_event_callback_vector().empty() ? polling_status::idle :
                                                     polling_status::busy;
    }

    std::size_t get_work_count()
    {
        std::size_t work_count = 0;
        {
            std::unique_lock<mutex_type> const lk(
                get_vector_mtx(), std::try_to_lock);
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
            return hpx::cuda::experimental::detail::poll();
        }

        std::size_t registered_work_count(void* /*context*/)
        {
            return get_work_count();
        }

        constexpr hpx::threads::policies::detail::polling_function
            polling_function{&registered_poll, &registered_work_count, nullptr};
    }    // namespace

    // -------------------------------------------------------------
    void register_polling(hpx::threads::thread_pool_base& pool)
    {
        // create the event pool (and with it initialize the CUDA runtime used
        // by this module) here instead of on the first call to poll() from a
        // worker thread: on Windows that first call failed intermittently
        // with cudaErrorNotSupported
        [[maybe_unused]] auto& event_pool = cuda_event_pool::get_event_pool();

#if defined(HPX_DEBUG)
        ++get_register_polling_count();
#endif
        cud_debug.debug(debug::str<>("enable polling"));
        auto* sched = pool.get_scheduler();
        sched->add_polling_function(&polling_function);
    }

    // -------------------------------------------------------------
    void unregister_polling(hpx::threads::thread_pool_base& pool)
    {
#if defined(HPX_DEBUG)
        {
            std::unique_lock<hpx::cuda::experimental::detail::mutex_type> lk(
                detail::get_vector_mtx());
            bool const event_queue_empty =
                get_event_callback_queue().size_approx() == 0;
            bool const event_vector_empty = get_event_callback_vector().empty();
            lk.unlock();
            HPX_ASSERT_MSG(event_queue_empty,
                "CUDA event polling was disabled while there are unprocessed "
                "CUDA events. Make sure CUDA event polling is not disabled too "
                "early.");
            HPX_ASSERT_MSG(event_vector_empty,
                "CUDA event polling was disabled while there are unprocessed "
                "CUDA events. Make sure CUDA event polling is not disabled too "
                "early.");
        }
#endif
        cud_debug.debug(debug::str<>("disable polling"));
        auto* sched = pool.get_scheduler();
        sched->remove_polling_function(&polling_function);
    }
}    // namespace hpx::cuda::experimental::detail

namespace hpx::cuda::experimental {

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
            detail::register_polling(pool);
            state.pool->get_scheduler()->remove_polling_function(
                &detail::polling_function);
            state.pool = &pool;
        }
    }
}    // namespace hpx::cuda::experimental
