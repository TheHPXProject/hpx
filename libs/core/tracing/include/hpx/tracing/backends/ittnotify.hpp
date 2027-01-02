//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#endif

#include <hpx/modules/itt_notify.hpp>
#include <hpx/tracing/backends/empty_device_timeline.hpp>

#if !defined(HPX_HAVE_TRACING_LOCK_EVENTS)
#include <hpx/tracing/backends/empty_lock_context.hpp>
#endif

namespace hpx::tracing {

    HPX_CXX_CORE_EXPORT using enable_parent_task_handler_type = bool (*)();

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT using annotation_handle = util::itt::string_handle;

    HPX_CXX_CORE_EXPORT inline annotation_handle create_annotation_handle(
        char const* name) noexcept
    {
        return util::itt::string_handle(name);
    }

    ////////////////////////////////////////////////////////////////////////////
    /// Initialization data for a tracing region.
    HPX_CXX_CORE_EXPORT struct region_init_data
    {
        /// Name associated with the region.
        char const* name = nullptr;
        /// Phase of the HPX thread.
        std::size_t thread_phase = 0;
        /// Pointer identifying the HPX thread.
        void const* thread_ptr = nullptr;
        /// Whether the HPX thread is stackless.
        bool is_stackless = false;
        /// Address associated with the region, when applicable.
        std::size_t address = 0;
        /// Whether the region is identified by an address.
        bool is_address_type = false;
        /// Annotation handle associated with the region.
        annotation_handle handle;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Holds ITT state for tracing a scheduling loop.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT loop_context
    {
        explicit loop_context() noexcept;
        ~loop_context();

        loop_context(loop_context const&) = delete;
        loop_context& operator=(loop_context const&) = delete;

        /// ITT stack context for this loop.
        util::itt::stack_context stack_ctx;
        /// ITT domain used by the loop.
        util::itt::domain const& domain;
        /// ITT string handle for the task identifier.
        util::itt::string_handle task_id;
        /// ITT string handle for the task phase.
        util::itt::string_handle task_phase;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Scoped ITT tracing region.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT region
    {
        /// Starts a region using the supplied context and initialization data.
        explicit region(
            loop_context& ctx, region_init_data const& data, std::size_t);
        ~region();

        region(region const&) = delete;
        region& operator=(region const&) = delete;

    private:
        static util::itt::task make_task(
            loop_context& ctx, region_init_data const& data);

        util::itt::caller_context cctx;
        util::itt::task task;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Marks a named ITT event.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] mark_event
    {
        /// Marks the event with the given name.
        HPX_CORE_EXPORT explicit mark_event(char const* name) noexcept;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Initialization data for a fiber tracing region.
    HPX_CXX_CORE_EXPORT struct fiber_region_init_data
    {
        /// Name used for the fiber region.
        char const* name = nullptr;
    };

    // The regions are entered on every suspension and every background work
    // call: while ITT is inactive they cost a check of use_ittnotify_api, the
    // task is started out of line only while it is active.

    /// Scoped ITT tracing region for a fiber.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] fiber_region
    {
        /// Starts a fiber region on the specified worker.
        explicit fiber_region(
            fiber_region_init_data const& data, std::size_t num_thread) noexcept
        {
            if (use_ittnotify_api)
            {
                start(data, num_thread);
            }
        }

        fiber_region(fiber_region const&) = delete;
        fiber_region& operator=(fiber_region const&) = delete;

    private:
        HPX_CORE_EXPORT void start(fiber_region_init_data const& data,
            std::size_t num_thread) noexcept;

        std::optional<util::itt::task> task_;
    };

    /// Scoped region for the background thread of a worker. It runs in every
    /// round of the scheduling loop, mostly without anything to do, so its
    /// fiber is entered only once it opens a zone.
    /// ITT has no fibers, and the background work is a task of its own.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] background_fiber_region
    {
        /// Constructs a no-op background fiber region scope.
        constexpr explicit background_fiber_region(
            fiber_region_init_data const&, std::size_t) noexcept
        {
        }
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Scoped ITT marker for a suspended fiber.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] fiber_suspend_region
    {
        /// Starts a suspension region with the given description.
        explicit fiber_suspend_region(char const* desc) noexcept
        {
            if (use_ittnotify_api)
            {
                start(desc);
            }
        }

        fiber_suspend_region(fiber_suspend_region const&) = delete;
        fiber_suspend_region& operator=(fiber_suspend_region const&) = delete;

    private:
        HPX_CORE_EXPORT void start(char const* desc) noexcept;

        // overlapped_task, not task: the region can span a self.yield()
        // and be destroyed on a different worker than it was constructed
        // on. __itt_task_end without an id would close whatever is on the
        // resuming worker's stack.
        std::optional<util::itt::overlapped_task> task_;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Scoped ITT tracing region for background work.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] background_work_region
    {
        /// Starts a background-work region on the specified worker.
        explicit background_work_region(std::size_t num_thread = 0) noexcept
        {
            if (use_ittnotify_api)
            {
                start(num_thread);
            }
        }

        background_work_region(background_work_region const&) = delete;
        background_work_region& operator=(
            background_work_region const&) = delete;

    private:
        HPX_CORE_EXPORT void start(std::size_t num_thread) noexcept;

        std::optional<util::itt::task> task_;
    };

    // Off by default, as for Tracy, so that a build without the option has no
    // ITT calls in hpx::mutex and the spinlocks.
#if defined(HPX_HAVE_TRACING_LOCK_EVENTS)
    ////////////////////////////////////////////////////////////////////////////
    /// \cond NOINTERNAL
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] lock_context
    {
        explicit lock_context(
            char const* name = nullptr, void const* addr = nullptr) noexcept
          : addr_(addr)
        {
            if (addr_)
                HPX_ITT_SYNC_CREATE(
                    const_cast<void*>(addr_), name ? name : "sync", "");
        }
        explicit lock_context(char const* prefix, char const* suffix,
            void const* addr = nullptr) noexcept
          : addr_(addr)
        {
            if (addr_)
                HPX_ITT_SYNC_CREATE(const_cast<void*>(addr_),
                    prefix ? prefix : "sync", suffix ? suffix : "");
        }

        ~lock_context()
        {
            if (addr_)
                HPX_ITT_SYNC_DESTROY(const_cast<void*>(addr_));
        }

        bool before_lock() const noexcept
        {
            if (addr_)
                HPX_ITT_SYNC_PREPARE(const_cast<void*>(addr_));
            return addr_ != nullptr;
        }

        void after_lock() const noexcept
        {
            if (addr_)
                HPX_ITT_SYNC_ACQUIRED(const_cast<void*>(addr_));
        }

        void after_try_lock(bool success) const noexcept
        {
            if (addr_)
            {
                if (success)
                    HPX_ITT_SYNC_ACQUIRED(const_cast<void*>(addr_));
                else
                    HPX_ITT_SYNC_CANCEL(const_cast<void*>(addr_));
            }
        }

        void before_unlock() const noexcept
        {
            if (addr_)
                HPX_ITT_SYNC_RELEASING(const_cast<void*>(addr_));
        }

        void after_unlock() const noexcept
        {
            if (addr_)
                HPX_ITT_SYNC_RELEASED(const_cast<void*>(addr_));
        }

    private:
        void const* addr_ = nullptr;
    };
    /// \endcond
#endif    // HPX_HAVE_TRACING_LOCK_EVENTS

    ////////////////////////////////////////////////////////////////////////////
    namespace detail {
        HPX_CXX_CORE_EXPORT inline void sync_prepare(void const* addr) noexcept
        {
            if (addr)
                HPX_ITT_SYNC_PREPARE(const_cast<void*>(addr));
        }
        HPX_CXX_CORE_EXPORT inline void sync_acquired(void const* addr) noexcept
        {
            if (addr)
                HPX_ITT_SYNC_ACQUIRED(const_cast<void*>(addr));
        }
        HPX_CXX_CORE_EXPORT inline void sync_cancel(void const* addr) noexcept
        {
            if (addr)
                HPX_ITT_SYNC_CANCEL(const_cast<void*>(addr));
        }
        HPX_CXX_CORE_EXPORT inline void sync_releasing(
            void const* addr) noexcept
        {
            if (addr)
                HPX_ITT_SYNC_RELEASING(const_cast<void*>(addr));
        }
        HPX_CXX_CORE_EXPORT inline void sync_released(void const* addr) noexcept
        {
            if (addr)
                HPX_ITT_SYNC_RELEASED(const_cast<void*>(addr));
        }
    }    // namespace detail

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT inline void set_thread_name(char const* name) noexcept
    {
        HPX_ITT_THREAD_SET_NAME(name);
    }

    ////////////////////////////////////////////////////////////////////////////
    // ITT has no rename_region equivalent
    HPX_CXX_CORE_EXPORT constexpr char const* rename_region(
        char const*) noexcept
    {
        return nullptr;
    }

    ////////////////////////////////////////////////////////////////////////////
    /// No-op task timer data for the ITT backend.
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

#if defined(HPX_HAVE_TRACING_LIFECYCLE_EVENTS)
    // The task-lifecycle signals drive ITT overlapped tasks so VTune can
    // follow a fiber as it migrates between worker threads. They run for
    // every task: the live tool state is checked inline, the signal is
    // emitted out of line only while ITT is active.
    namespace detail {

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_staged(
            char const* name, void const* task_id) noexcept;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_created(char const* name,
            void const* task_id, void const* parent_id) noexcept;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_executing(
            void const* task_id, char const* name, std::size_t worker) noexcept;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_yielded(
            void const* task_id, char const* name) noexcept;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_suspended(
            void const* task_id, char const* name, char const* desc) noexcept;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_resumed(
            void const* task_id, char const* name, char const* desc) noexcept;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_completed(
            void const* task_id, char const* name) noexcept;
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void task_deleted(
            void const* task_id) noexcept;
    }    // namespace detail

    HPX_CXX_CORE_EXPORT inline void task_staged(
        char const* name, void const* task_id = nullptr) noexcept
    {
        if (use_ittnotify_api)
            detail::task_staged(name, task_id);
    }

    HPX_CXX_CORE_EXPORT inline void task_created(char const* name,
        void const* task_id, void const* parent_id = nullptr) noexcept
    {
        if (use_ittnotify_api)
            detail::task_created(name, task_id, parent_id);
    }

    HPX_CXX_CORE_EXPORT inline void task_executing(
        void const* task_id, char const* name, std::size_t worker) noexcept
    {
        if (use_ittnotify_api)
            detail::task_executing(task_id, name, worker);
    }

    HPX_CXX_CORE_EXPORT inline void task_yielded(
        void const* task_id, char const* name) noexcept
    {
        if (use_ittnotify_api)
            detail::task_yielded(task_id, name);
    }

    HPX_CXX_CORE_EXPORT inline void task_suspended(void const* task_id,
        char const* name, char const* desc = nullptr) noexcept
    {
        if (use_ittnotify_api)
            detail::task_suspended(task_id, name, desc);
    }

    HPX_CXX_CORE_EXPORT inline void task_resumed(void const* task_id,
        char const* name, char const* desc = nullptr) noexcept
    {
        if (use_ittnotify_api)
            detail::task_resumed(task_id, name, desc);
    }

    HPX_CXX_CORE_EXPORT inline void task_completed(
        void const* task_id, char const* name) noexcept
    {
        if (use_ittnotify_api)
            detail::task_completed(task_id, name);
    }

    HPX_CXX_CORE_EXPORT inline void task_deleted(void const* task_id) noexcept
    {
        if (use_ittnotify_api)
            detail::task_deleted(task_id);
    }
#else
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
#endif

    /// \brief Producer-side signal: future state fulfilled (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void future_fulfilled(
        void const*, char const* = nullptr) noexcept
    {
    }

    /// \brief Producer-side signal: future exception set (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void future_exception_set(
        void const*, char const* = nullptr) noexcept
    {
    }

    /// \brief Consumer-side signal: continuation started (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void continuation_run(
        void const* = nullptr) noexcept
    {
    }

    /// \brief Consumer-side signal: continuation finished (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void continuation_finished(
        void const* = nullptr) noexcept
    {
    }

    /// \brief Consumer-side signal: handle_on_completed fired (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void handle_on_completed_fired(
        void const* = nullptr) noexcept
    {
    }

    /// \brief Signal emitted when a worker thread steals a task from
    ///        another worker.
#if defined(HPX_HAVE_TRACING_WORK_STEALING_EVENTS)
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void work_stolen(std::size_t thief,
        std::size_t victim, void const* task_id,
        char const* name = nullptr) noexcept;
#else
    HPX_CXX_CORE_EXPORT constexpr void work_stolen(
        std::size_t, std::size_t, void const*, char const* = nullptr) noexcept
    {
    }
#endif

    /// \brief Frame boundary marker.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void frame_mark(
        char const* name = nullptr) noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void os_thread_sleep(
        std::size_t num_thread) noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void tracing_init(char const*, int,
        char**, std::uint32_t = 0, std::uint32_t = 1,
        std::string_view = {}) noexcept;

    HPX_CXX_CORE_EXPORT constexpr void tracing_finalize() noexcept {}

    HPX_CXX_CORE_EXPORT inline void register_thread(char const* name) noexcept
    {
        HPX_ITT_THREAD_SET_NAME(name);
    }

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void create_counter(
        std::string const& full_name, std::string const& short_name) noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void sample_counter(
        std::string const& name, std::string const& short_name,
        double value) noexcept;

#if defined(HPX_HAVE_PARCEL_PROFILING)
    // The parcel signals are only called when parcel profiling is enabled,
    // so they are emitted out-of-line under the same guard and stay no-ops
    // otherwise.

    /// \brief Parcel-send signal: emitted from the parcelport's write
    ///        handler, once the write of the parcel has completed.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void send_parcel(std::uint64_t tag_msb,
        std::uint64_t tag_lsb, std::uint64_t size,
        std::uint64_t target_locality_id) noexcept;

    /// \brief Parcel-receive signal: parcel arrived.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void recv_parcel(std::uint64_t tag_msb,
        std::uint64_t tag_lsb, std::uint64_t source_locality_id) noexcept;

    /// \brief Parcel-scheduled signal: action entered local scheduler.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_scheduled(
        std::uint64_t tag_msb, std::uint64_t tag_lsb,
        std::uint64_t source_locality_id,
        std::uint64_t source_thread_id) noexcept;

    /// \brief Parcel-created signal: parcel initialized for sending, emitted
    ///        once by the locality that created it.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_created(
        std::uint64_t tag_msb, std::uint64_t tag_lsb, char const* action_name,
        std::uint64_t target_locality_id,
        std::uint64_t parent_thread_id) noexcept;

    /// \brief Parcel-action-done signal: the action of a received parcel has
    ///        run inline, on the thread that handled the parcel.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_action_done(
        std::uint64_t tag_msb, std::uint64_t tag_lsb) noexcept;
#else
    /// \brief Parcel-send signal: parcel handed to parcelport
    ///        (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void send_parcel(std::uint64_t /*tag_msb*/,
        std::uint64_t /*tag_lsb*/, std::uint64_t /*size*/,
        std::uint64_t /*target_locality_id*/) noexcept
    {
    }

    /// \brief Parcel-receive signal: parcel arrived (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void recv_parcel(std::uint64_t /*tag_msb*/,
        std::uint64_t /*tag_lsb*/,
        std::uint64_t /*source_locality_id*/) noexcept
    {
    }

    /// \brief Parcel-scheduled signal: action entered local scheduler
    ///        (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void parcel_scheduled(
        std::uint64_t /*tag_msb*/, std::uint64_t /*tag_lsb*/,
        std::uint64_t /*source_locality_id*/,
        std::uint64_t /*source_thread_id*/) noexcept
    {
    }

    /// \brief Parcel-created signal: parcel initialized for sending
    ///        (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void parcel_created(std::uint64_t /*tag_msb*/,
        std::uint64_t /*tag_lsb*/, char const* /*action_name*/,
        std::uint64_t /*target_locality_id*/,
        std::uint64_t /*parent_thread_id*/) noexcept
    {
    }

    /// \brief Parcel-action-done signal: direct action of a received parcel
    ///        has run (no-op stub for ITTNotify).
    HPX_CXX_CORE_EXPORT constexpr void parcel_action_done(
        std::uint64_t /*tag_msb*/, std::uint64_t /*tag_lsb*/) noexcept
    {
    }
#endif

    HPX_CXX_CORE_EXPORT constexpr void set_enable_parent_task_handler(
        enable_parent_task_handler_type) noexcept
    {
    }

}    // namespace hpx::tracing
