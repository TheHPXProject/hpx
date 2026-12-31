//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#endif
#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <string>
#include <string_view>
#endif

#include <hpx/modules/tracy.hpp>

#if !defined(HPX_HAVE_TRACING_LOCK_EVENTS)
#include <hpx/tracing/backends/empty_lock_context.hpp>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::tracing {

    HPX_CXX_CORE_EXPORT using enable_parent_task_handler_type = bool (*)();

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT using annotation_handle = char const*;

    HPX_CXX_CORE_EXPORT constexpr annotation_handle create_annotation_handle(
        char const* name) noexcept
    {
        return name;
    }

    // Goes through hpx::tracy so users need no Tracy headers and the
    // symbol is exported from hpx_core on Windows.
    namespace detail {
        HPX_CXX_CORE_EXPORT inline bool is_profiler_connected() noexcept
        {
            return hpx::tracy::is_profiler_connected();
        }
    }    // namespace detail

    ////////////////////////////////////////////////////////////////////////////
    /// Whether HPX records anything while a profiler is connected (the
    /// default): zones, messages, fibers and values. While it is disabled, a
    /// zone or a message only costs the test of a flag, without asking Tracy.
    /// Each start of the runtime sets it to the value of hpx.tracing.enabled.
    /// After that it can be called at any time, for instance to leave out how a
    /// program starts. What has begun is recorded to its end: a zone that is
    /// open, a task that has a fiber (its suspensions), and a lock that was
    /// created while enabled. What begins while disabled isn't recorded, except
    /// that a task gets its fiber when it runs again after enabling. This holds
    /// for the task that enables it, too: its own zones are recorded once it
    /// has yielded or was suspended.
    HPX_CXX_CORE_EXPORT inline void enable_tracing(bool const enable) noexcept
    {
        hpx::tracy::enable(enable);
    }

    /// The value last given to enable_tracing.
    HPX_CXX_CORE_EXPORT [[nodiscard]] inline bool is_tracing_enabled() noexcept
    {
        return hpx::tracy::is_enabled();
    }

    ////////////////////////////////////////////////////////////////////////////
    /// Initialization data for a tracing region.
    HPX_CXX_CORE_EXPORT struct region_init_data
    {
        /// Name associated with the region.
        char const* name = nullptr;
        /// Phase of the HPX thread.
        std::size_t thread_phase = 0;
        /// Whether the HPX thread is stackless.
        bool is_stackless = false;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// No-op loop context for the Tracy backend.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] loop_context
    {
        constexpr explicit loop_context() noexcept {}

        ~loop_context() = default;

        loop_context(loop_context const&) = delete;
        loop_context& operator=(loop_context const&) = delete;
    };

    ////////////////////////////////////////////////////////////////////////////
    // RAII correctness: instances constructed while disconnected must not
    // emit on destruction, even if a client connects mid-lifetime. The
    // inner `hpx::tracy::*` impl captures the connected state at ctor and
    // honours it in its own dtor; the outer wrapper defers to that byte.
    /// Scoped Tracy region.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT region
    {
        /// Starts a region using the supplied data and worker number.
        explicit region(loop_context&, region_init_data const& init_data,
            std::size_t num_thread) noexcept;

        ~region();

    private:
        static hpx::tracy::region create_tracy_region(
            region_init_data const& data, std::size_t num_thread) noexcept;

        hpx::tracy::region impl;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Marks a named Tracy event.
    // Everything is inline, so that one that isn't recorded needs no calls.
    HPX_CXX_CORE_EXPORT struct mark_event
    {
        /// Marks the event with the given name.
        explicit mark_event(char const* name) noexcept
          : impl(name, detail::is_profiler_connected())
        {
        }

    private:
        hpx::tracy::mark_event impl;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// The timeline of a device in the recording, for work that a program only
    /// learns about afterwards, such as programs on the cores of an
    /// accelerator.
    /// Not for more than one thread at a time. A recording has room for 256 of
    /// them, also counting those that don't exist any more.
    HPX_CXX_CORE_EXPORT struct device_timeline
    {
        /// name is copied
        explicit device_timeline(char const* name) noexcept
          : impl(name)
        {
        }

        /// Whether zones are recorded now. If not, there is no need to collect
        /// their times.
        [[nodiscard]] static bool is_recording() noexcept
        {
            return detail::is_profiler_connected();
        }

        /// Something ran on the device from begin to end, in nanoseconds of
        /// std::chrono::steady_clock. The zones of a timeline must not overlap
        /// and come in the order of their times. name is copied.
        void zone(char const* name, std::uint64_t const begin,
            std::uint64_t const end) noexcept
        {
            if (is_recording())
                impl.zone(name, begin, end);
        }

    private:
        hpx::tracy::device_timeline impl;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Initialization data for a fiber tracing region.
    HPX_CXX_CORE_EXPORT struct fiber_region_init_data
    {
        /// Name associated with the region.
        char const* name = nullptr;
        /// Name associated with the fiber.
        char const* fiber_name = nullptr;
        /// Whether the HPX thread is stackless.
        bool is_stackless = false;
    };

    HPX_CXX_CORE_EXPORT struct background_fiber_region;

    /// Scoped Tracy region for a fiber.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT fiber_region
    {
        /// Starts a fiber region on the specified worker.
        explicit fiber_region(fiber_region_init_data const& data,
            std::size_t num_thread) noexcept;

        ~fiber_region();

    private:
        static hpx::tracy::fiber_region create_tracy_fiber_region(
            fiber_region_init_data const& data, std::size_t num_thread,
            bool on_demand = false) noexcept;

        friend struct background_fiber_region;

        hpx::tracy::fiber_region impl;
    };

    /// Scoped region for the background thread of a worker. It runs in every
    /// round of the scheduling loop, mostly without anything to do, so its
    /// fiber is entered only once it opens a zone.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT background_fiber_region
    {
        /// Prepares the fiber region on the specified worker.
        explicit background_fiber_region(fiber_region_init_data const& data,
            std::size_t num_thread) noexcept;

        ~background_fiber_region();

    private:
        hpx::tracy::fiber_region impl;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Scoped Tracy marker for a suspended fiber.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT fiber_suspend_region
    {
        /// Starts a suspension region with the given description.
        explicit fiber_suspend_region(char const* desc) noexcept;
        ~fiber_suspend_region();

    private:
        // Private delegating ctor so `is_profiler_connected()` is queried
        // exactly once, then the snapshotted `active` flag is passed twice
        // into `impl`'s ctor without a second atomic load that could race
        // with a mid-lifetime client connect.
        explicit fiber_suspend_region(char const* desc, bool active) noexcept;

        hpx::tracy::fiber_suspend_region impl;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Whether each round of background work is recorded (the default): its
    /// zone and the messages that the background thread executes and yields. A
    /// worker without other work does millions of rounds, which are most of a
    /// recording then. Called at startup with the value of
    /// hpx.tracing.background_work, and can be called at any time: a zone that
    /// is open still gets its end.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void trace_background_work(
        bool enable) noexcept;

    /// The value last given to trace_background_work.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool
    is_background_work_traced() noexcept;

    /// Scoped Tracy region for background work.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT background_work_region
    {
        /// Starts a background-work region on the specified worker.
        explicit background_work_region(std::size_t num_thread) noexcept;
        ~background_work_region();

        background_work_region(background_work_region const&) = delete;
        background_work_region& operator=(
            background_work_region const&) = delete;

    private:
        hpx::tracy::background_work_region impl;
    };

    // Off by default: Tracy keeps every announced lock in its on-demand queue
    // for the life of the process, even when no profiler ever connects.
#if defined(HPX_HAVE_TRACING_LOCK_EVENTS)
    ////////////////////////////////////////////////////////////////////////////
    // lock_context: TracyCLockAnnounce / TracyCLockTerminate in ctor/dtor are
    // safe whether Tracy is connected or not, so only the four take/release
    // member functions depend on the connection. The ctor snapshots the
    // connected state so that a lock announced while disconnected keeps
    // skipping its per-cycle events even if a client connects mid-lifetime --
    // announce and per-cycle events stay consistent. A lock created while
    // tracing is disabled isn't announced at all, and has no context.
    /// \cond NOINTERNAL
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] lock_context
    {
        HPX_CORE_EXPORT explicit lock_context(
            char const* name = nullptr, void const* addr = nullptr) noexcept;
        HPX_CORE_EXPORT explicit lock_context(char const* prefix,
            char const* suffix, void const* addr = nullptr) noexcept;

        HPX_CORE_EXPORT ~lock_context();

        lock_context(lock_context const&) = delete;
        lock_context& operator=(lock_context const&) = delete;

        HPX_CORE_EXPORT bool before_lock() const noexcept;
        HPX_CORE_EXPORT void after_lock() const noexcept;
        HPX_CORE_EXPORT void after_try_lock(bool acquired) const noexcept;
        HPX_CORE_EXPORT void before_unlock() const noexcept;
        HPX_CORE_EXPORT void after_unlock() const noexcept;

    private:
        hpx::tracy::lock_data impl;
        bool active_;    // depends on impl
    };
    /// \endcond
#endif    // HPX_HAVE_TRACING_LOCK_EVENTS

    ////////////////////////////////////////////////////////////////////////////
    namespace detail {
        HPX_CXX_CORE_EXPORT constexpr void sync_prepare(void const*) noexcept {}
        HPX_CXX_CORE_EXPORT constexpr void sync_acquired(void const*) noexcept
        {
        }
        HPX_CXX_CORE_EXPORT constexpr void sync_cancel(void const*) noexcept {}
        HPX_CXX_CORE_EXPORT constexpr void sync_releasing(void const*) noexcept
        {
        }
        HPX_CXX_CORE_EXPORT constexpr void sync_released(void const*) noexcept
        {
        }
    }    // namespace detail

    ////////////////////////////////////////////////////////////////////////////
    /// \brief Set the OS thread name in the profiler timeline.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_thread_name(
        char const* name) noexcept;

    ////////////////////////////////////////////////////////////////////////////
    namespace detail {
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT char const* rename_region_impl(
            char const* name) noexcept;
    }    // namespace detail

    /// \brief Rename the currently active region on this thread; returns
    ///        the previous name, or the caller's input if no rename occurred.
    // Disconnected path returns the caller's input, mirroring the underlying
    // `hpx::tracy::detail::rename_region`'s in-fiber no-op. Returning nullptr
    // would risk a strlen(nullptr) if a caller later restored a saved name.
    HPX_CXX_CORE_EXPORT inline char const* rename_region(
        char const* name) noexcept
    {
        if (!detail::is_profiler_connected())
            return name;
        return detail::rename_region_impl(name);
    }

    ////////////////////////////////////////////////////////////////////////////
    /// No-op task timer data for the Tracy backend.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] task_timer_data
    {
        /// Returns false because this backend has no task timer.
        constexpr static bool valid() noexcept
        {
            return false;
        }
    };

    HPX_CXX_CORE_EXPORT constexpr task_timer_data create_task_timer(
        threads::thread_description const&, std::uint32_t,
        threads::thread_id const&) noexcept
    {
        return {};
    }

    HPX_CXX_CORE_EXPORT constexpr void update_task_timer(
        task_timer_data&, char const*) noexcept
    {
    }

    /// \cond NOINTERNAL
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] scoped_task_timer
    {
        constexpr explicit scoped_task_timer(task_timer_data) noexcept {}

        constexpr void stop() noexcept {}
        constexpr void yield() noexcept {}

        template <typename T, typename State>
        constexpr void handle_post_execution(T* thrdptr, State s) noexcept
        {
            if (s == State::terminated || s == State::deleted)
            {
                thrdptr->set_timer_data({});
            }
        }
    };
    /// \endcond

    namespace detail {
#if defined(HPX_HAVE_TRACING_LIFECYCLE_EVENTS)
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_staged_impl(
            char const* description,
            void const* parent_task_id = nullptr) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_created_impl(
            char const* description, void const* task_id,
            void const* parent_task_id = nullptr) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_executing_impl(
            void const* task_id, char const* description,
            std::size_t worker_thread) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_yielded_impl(
            void const* task_id, char const* description) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_suspended_impl(
            void const* task_id, char const* description,
            char const* reason = nullptr) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_resumed_impl(
            void const* task_id, char const* description,
            char const* wake_reason = nullptr) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_completed_impl(
            void const* task_id, char const* description) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_deleted_impl(
            void const* task_id) noexcept;
#endif    // HPX_HAVE_TRACING_LIFECYCLE_EVENTS
    }    // namespace detail

    // Inline gate wrappers. When the profiler is not connected, each wrapper
    // short-circuits on a single atomic load. HPX_HAVE_TRACING_LIFECYCLE_EVENTS
    // compiles the wrapper body to a constexpr no-op, so the runtime check and
    // the _impl call are elided; argument evaluation at each call site is
    // unchanged.
#if defined(HPX_HAVE_TRACING_LIFECYCLE_EVENTS)

    /// \brief Task-lifecycle signal: task description registered before the
    ///        thread object exists.
    ///
    /// \param parent_task_id  Optional pointer to the spawning task, for
    ///                        parent-child correlation.
    HPX_CXX_CORE_EXPORT inline void task_staged(
        char const* description, void const* parent_task_id = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::task_staged_impl(description, parent_task_id);
    }

    /// \brief Task-lifecycle signal: thread object fully constructed.
    ///
    /// \param parent_task_id  Optional pointer to the spawning task, for
    ///                        parent-child correlation.
    HPX_CXX_CORE_EXPORT inline void task_created(char const* description,
        void const* task_id, void const* parent_task_id = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::task_created_impl(description, task_id, parent_task_id);
    }

    /// \brief Task-lifecycle signal: task begins executing on a worker thread.
    ///
    /// \param worker_thread  Index of the worker executing this task.
    HPX_CXX_CORE_EXPORT inline void task_executing(void const* task_id,
        char const* description, std::size_t worker_thread) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::task_executing_impl(task_id, description, worker_thread);
    }

    /// \brief Task-lifecycle signal: task voluntarily yielded to the scheduler.
    HPX_CXX_CORE_EXPORT inline void task_yielded(
        void const* task_id, char const* description) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::task_yielded_impl(task_id, description);
    }

    /// \brief Task-lifecycle signal: task blocked on an external resource.
    ///
    /// \param reason  Optional description of what the task is waiting on.
    HPX_CXX_CORE_EXPORT inline void task_suspended(void const* task_id,
        char const* description, char const* reason = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::task_suspended_impl(task_id, description, reason);
    }

    /// \brief Task-lifecycle signal: task unblocked and returned to a
    ///        pending state.
    ///
    /// \param wake_reason  Optional description of what unblocked the task.
    HPX_CXX_CORE_EXPORT inline void task_resumed(void const* task_id,
        char const* description, char const* wake_reason = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::task_resumed_impl(task_id, description, wake_reason);
    }

    /// \brief Task-lifecycle signal: task finished its execution loop.
    HPX_CXX_CORE_EXPORT inline void task_completed(
        void const* task_id, char const* description) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::task_completed_impl(task_id, description);
    }

    /// \brief Task-lifecycle signal: task identity removed from scheduler maps.
    HPX_CXX_CORE_EXPORT inline void task_deleted(void const* task_id) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::task_deleted_impl(task_id);
    }

#else

    // Gated-off versions mirror the empty-backend shape (unnamed parameters,
    // constexpr no-op) so the wrapper inlines away at every existing site.
    HPX_CXX_CORE_EXPORT constexpr void task_staged(
        char const*, void const* = nullptr) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void task_created(
        char const*, void const*, void const* = nullptr) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void task_executing(
        void const*, char const*, std::size_t) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void task_yielded(
        void const*, char const*) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void task_suspended(
        void const*, char const*, char const* = nullptr) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void task_resumed(
        void const*, char const*, char const* = nullptr) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void task_completed(
        void const*, char const*) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void task_deleted(void const*) noexcept {}

#endif    // HPX_HAVE_TRACING_LIFECYCLE_EVENTS

    ////////////////////////////////////////////////////////////////////////////
    // Causal tracing: future fulfillment signals.
    //
    // These functions emit a producer-side Tracy message at the exact point a
    // future shared state transitions to ready. The `future_id` parameter is
    // the address of the `future_data` shared state and acts as a stable
    // correlation key: a consumer thread's subsequent `task_resumed` event
    // (emitted by thread_helpers.cpp) can be visually linked to the preceding
    // `future_fulfilled` / `future_exception_set` message in the Tracy log.
    //
    // Placement contract: both functions must be called after the atomic state
    // CAS succeeds (so `future_id` is already observable as ready by any
    // newly-woken consumer) and before `cond_.notify_one()` fires (so the
    // producer message precedes the consumer wake-up in wall-clock order).

    namespace detail {
#if defined(HPX_HAVE_TRACING_CAUSAL_EVENTS)
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void future_fulfilled_impl(
            void const* future_id, char const* desc = nullptr) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void future_exception_set_impl(
            void const* future_id, char const* desc = nullptr) noexcept;

        // Active-continuations counter. Two gates apply at different levels.
        // Runtime (profiler connected or not): continuation_run/finished bump
        // this on every call regardless of connection state, so a run that
        // spans a disconnect/connect transition leaves no drift. Only the
        // Tracy emission (message + sample_value + fiber text) is gated on
        // is_profiler_connected(). Compile (HPX_HAVE_TRACING_CAUSAL_EVENTS):
        // the counter and its updates are compiled out together with the
        // rest of the causal machinery; nothing outside these _emit bodies
        // reads it.
        //
        // The plot value is loaded inside each _emit body rather than
        // snapshotted at the fetch_add/fetch_sub call site, so that Tracy
        // records the counter's value at emit time rather than at update
        // time. This avoids the reordering artefact where two concurrent
        // continuations could publish stale snapshots to the plot.
        HPX_CORE_EXPORT extern std::atomic<std::int64_t> g_active_continuations;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void continuation_run_emit(
            void const* task_id) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void
        continuation_finished_emit() noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void handle_on_completed_fired_impl(
            void const* task_id = nullptr) noexcept;
#endif    // HPX_HAVE_TRACING_CAUSAL_EVENTS

#if defined(HPX_HAVE_TRACING_WORK_STEALING_EVENTS)
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void work_stolen_impl(
            std::size_t thief_id, std::size_t victim_id, void const* task_id,
            char const* desc = nullptr) noexcept;
#endif    // HPX_HAVE_TRACING_WORK_STEALING_EVENTS

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void frame_mark_impl(
            char const* name = nullptr) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void os_thread_sleep_impl(
            std::size_t num_thread) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void send_parcel_impl(
            std::uint64_t tag_msb, std::uint64_t tag_lsb, std::uint64_t size,
            std::uint64_t target_locality_id) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void recv_parcel_impl(
            std::uint64_t tag_msb, std::uint64_t tag_lsb,
            std::uint64_t source_locality_id) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_scheduled_impl(
            std::uint64_t tag_msb, std::uint64_t tag_lsb,
            std::uint64_t source_locality_id,
            std::uint64_t source_thread_id) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_created_impl(
            std::uint64_t tag_msb, std::uint64_t tag_lsb,
            char const* action_name, std::uint64_t target_locality_id,
            std::uint64_t parent_thread_id) noexcept;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_action_done_impl(
            std::uint64_t tag_msb, std::uint64_t tag_lsb) noexcept;
    }    // namespace detail

    // HPX_HAVE_TRACING_CAUSAL_EVENTS gates the producer wrappers and the
    // consumer wrappers together, including the g_active_continuations
    // fetch_add/fetch_sub inside continuation_run/finished. Nothing outside
    // these wrappers reads that counter, so gating it off leaves nothing
    // stale.
#if defined(HPX_HAVE_TRACING_CAUSAL_EVENTS)

    /// \brief Producer-side signal: a future shared state was set to a value.
    ///
    /// \param future_id  Pointer to the `future_data` shared state. Used
    ///                   as a stable identifier to correlate producer and
    ///                   consumer events in the Tracy message log.
    /// \param desc       Optional description of the producing context
    ///                   (e.g. the name of the promise or task).
    HPX_CXX_CORE_EXPORT inline void future_fulfilled(
        void const* future_id, char const* desc = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::future_fulfilled_impl(future_id, desc);
    }

    /// \brief Producer-side signal: a future shared state was set with an
    ///        exception.
    ///
    /// \param future_id  Pointer to the `future_data` shared state.
    /// \param desc       Optional description of the producing context.
    HPX_CXX_CORE_EXPORT inline void future_exception_set(
        void const* future_id, char const* desc = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::future_exception_set_impl(future_id, desc);
    }

    /// \brief Consumer-side signal: a continuation has started
    ///        executing, correlated with the source future state.
    HPX_CXX_CORE_EXPORT inline void continuation_run(
        void const* task_id = nullptr) noexcept
    {
        // Counter update runs unconditionally so the tally stays consistent
        // across connect/disconnect transitions -- see g_active_continuations.
        detail::g_active_continuations.fetch_add(1, std::memory_order_relaxed);
        if (!detail::is_profiler_connected())
            return;
        detail::continuation_run_emit(task_id);
    }

    /// \brief Consumer-side signal: a continuation has finished
    ///        executing.
    HPX_CXX_CORE_EXPORT inline void continuation_finished(
        void const* /* task_id */ = nullptr) noexcept
    {
        detail::g_active_continuations.fetch_sub(1, std::memory_order_relaxed);
        if (!detail::is_profiler_connected())
            return;
        detail::continuation_finished_emit();
    }

    /// \brief Consumer-side signal: handle_on_completed fired,
    ///        dispatching registered continuations.
    HPX_CXX_CORE_EXPORT inline void handle_on_completed_fired(
        void const* task_id = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::handle_on_completed_fired_impl(task_id);
    }

#else

    HPX_CXX_CORE_EXPORT constexpr void future_fulfilled(
        void const*, char const* = nullptr) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void future_exception_set(
        void const*, char const* = nullptr) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void continuation_run(
        void const* = nullptr) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void continuation_finished(
        void const* = nullptr) noexcept
    {
    }
    HPX_CXX_CORE_EXPORT constexpr void handle_on_completed_fired(
        void const* = nullptr) noexcept
    {
    }

#endif    // HPX_HAVE_TRACING_CAUSAL_EVENTS

    // HPX_HAVE_TRACING_WORK_STEALING_EVENTS gates the work-steal signal. The signal
    // is emitted from the scheduler's steal loop after a successful steal;
    // gating it off elides the runtime check and the _impl body.
#if defined(HPX_HAVE_TRACING_WORK_STEALING_EVENTS)

    /// \brief Signal emitted when a worker thread steals a task from
    ///        another worker.
    HPX_CXX_CORE_EXPORT inline void work_stolen(std::size_t thief_id,
        std::size_t victim_id, void const* task_id,
        char const* desc = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::work_stolen_impl(thief_id, victim_id, task_id, desc);
    }

#else

    HPX_CXX_CORE_EXPORT constexpr void work_stolen(
        std::size_t, std::size_t, void const*, char const* = nullptr) noexcept
    {
    }

#endif    // HPX_HAVE_TRACING_WORK_STEALING_EVENTS

    /// \brief Emit a frame/stage boundary marker in Tracy timeline.
    ///
    /// \param name  Optional name for the frame/stage.
    HPX_CXX_CORE_EXPORT inline void frame_mark(
        char const* name = nullptr) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::frame_mark_impl(name);
    }

    /// \brief Point message emitted just before an OS worker thread suspends
    ///        on its condition variable.
    ///
    /// \param num_thread  Index of the worker thread entering sleep.
    HPX_CXX_CORE_EXPORT inline void os_thread_sleep(
        std::size_t num_thread) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::os_thread_sleep_impl(num_thread);
    }

    // Non-empty version_info is recorded as a Tracy App Info line so a
    // capture can be correlated with the HPX build. Buffered by Tracy
    // until a profiler attaches.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void tracing_init(char const*, int,
        char**, std::uint32_t = 0, std::uint32_t = 1,
        std::string_view version_info = {}) noexcept;

    HPX_CXX_CORE_EXPORT constexpr void tracing_finalize() noexcept {}

    HPX_CXX_CORE_EXPORT constexpr void register_thread(char const*) noexcept {}

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void create_counter(
        std::string const& full_name, std::string const& short_name) noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void sample_counter(
        std::string const& name, std::string const& short_name,
        double value) noexcept;

    /// \brief Parcel-send signal: a parcel has been handed to the
    ///        parcelport for transmission.
    ///
    /// \param tag_msb              High 64 bits of the parcel id.
    /// \param tag_lsb              Low 64 bits of the parcel id. Together
    ///                             with tag_msb they form the full 128-bit
    ///                             id used to pair events across localities;
    ///                             lsb alone restarts per locality and
    ///                             would produce false matches.
    /// \param size                 Wire size of the parcel in bytes.
    /// \param target_locality_id   Destination locality id, or
    ///                             `naming::invalid_locality_id` if unknown.
    HPX_CXX_CORE_EXPORT inline void send_parcel(std::uint64_t tag_msb,
        std::uint64_t tag_lsb, std::uint64_t size,
        std::uint64_t target_locality_id) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::send_parcel_impl(tag_msb, tag_lsb, size, target_locality_id);
    }

    /// \brief Parcel-receive signal: a parcel has arrived and its header
    ///        has been deserialized.
    ///
    /// \param tag_msb              High 64 bits of the parcel id.
    /// \param tag_lsb              Low 64 bits of the parcel id.
    /// \param source_locality_id   Sending locality id, or
    ///                             `naming::invalid_locality_id` when the
    ///                             parcel has no source id yet (pre-AGAS
    ///                             handshake parcels).
    HPX_CXX_CORE_EXPORT inline void recv_parcel(std::uint64_t tag_msb,
        std::uint64_t tag_lsb, std::uint64_t source_locality_id) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::recv_parcel_impl(tag_msb, tag_lsb, source_locality_id);
    }

    /// \brief Parcel-scheduled signal: an action carried by a parcel has
    ///        been placed onto the local scheduler. Fires for deferred
    ///        receives (zero-copy or multi-parcel message), for
    ///        AGAS-routed parcels, and for parcels the AGAS re-route
    ///        chain delivered after a migration detection. Does not fire
    ///        for the non-deferred path where load_schedule schedules
    ///        inline.
    ///
    /// \param tag_msb              High 64 bits of the parcel id.
    /// \param tag_lsb              Low 64 bits of the parcel id.
    /// \param source_locality_id   Sending locality id (see recv_parcel).
    /// \param source_thread_id     Parent HPX thread id captured on the
    ///                             sender; may be 0 when unavailable.
    HPX_CXX_CORE_EXPORT inline void parcel_scheduled(std::uint64_t tag_msb,
        std::uint64_t tag_lsb, std::uint64_t source_locality_id,
        std::uint64_t source_thread_id) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::parcel_scheduled_impl(
            tag_msb, tag_lsb, source_locality_id, source_thread_id);
    }

    /// \brief Parcel-created signal: a parcel has been initialized for
    ///        sending (its id assigned), before it is serialized. Emitted
    ///        once for each parcel, by the locality that created it.
    ///
    /// \param tag_msb              High 64 bits of the parcel id.
    /// \param tag_lsb              Low 64 bits of the parcel id.
    /// \param action_name          Name of the action the parcel carries.
    /// \param target_locality_id   Destination locality id (see send_parcel). If
    ///                             the parcel is routed through AGAS, this is
    ///                             the locality that created the id of the
    ///                             destination.
    /// \param parent_thread_id     Parent of the HPX thread that created the
    ///                             parcel; may be 0 when unavailable.
    HPX_CXX_CORE_EXPORT inline void parcel_created(std::uint64_t tag_msb,
        std::uint64_t tag_lsb, char const* action_name,
        std::uint64_t target_locality_id,
        std::uint64_t parent_thread_id) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::parcel_created_impl(tag_msb, tag_lsb, action_name,
            target_locality_id, parent_thread_id);
    }

    /// \brief Parcel-action-done signal: the action carried by a received
    ///        parcel has run inline, on the thread that handled the parcel.
    ///        This is how direct actions run if that thread has enough stack
    ///        space. Not emitted for actions that run as tasks of their own.
    ///
    /// \param tag_msb              High 64 bits of the parcel id.
    /// \param tag_lsb              Low 64 bits of the parcel id.
    HPX_CXX_CORE_EXPORT inline void parcel_action_done(
        std::uint64_t tag_msb, std::uint64_t tag_lsb) noexcept
    {
        if (!detail::is_profiler_connected())
            return;
        detail::parcel_action_done_impl(tag_msb, tag_lsb);
    }

    HPX_CXX_CORE_EXPORT constexpr void set_enable_parent_task_handler(
        enable_parent_task_handler_type) noexcept
    {
    }

}    // namespace hpx::tracing

#include <hpx/config/warnings_suffix.hpp>
