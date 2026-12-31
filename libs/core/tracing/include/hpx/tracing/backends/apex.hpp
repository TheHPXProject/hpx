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
#include <string>
#include <string_view>
#endif

#include <hpx/tracing/backends/empty_device_timeline.hpp>

namespace hpx::tracing {

    HPX_CXX_CORE_EXPORT using enable_parent_task_handler_type = bool (*)();

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT using annotation_handle = char const*;

    HPX_CXX_CORE_EXPORT constexpr annotation_handle create_annotation_handle(
        char const* name) noexcept
    {
        return name;
    }

    ////////////////////////////////////////////////////////////////////////////
    /// Initialization data for a tracing region.
    HPX_CXX_CORE_EXPORT struct region_init_data
    {
    };

    ////////////////////////////////////////////////////////////////////////////
    /// No-op tracing context for a scheduling loop in the APEX backend.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] loop_context
    {
        constexpr explicit loop_context() noexcept {}

        ~loop_context() = default;

        loop_context(loop_context const&) = delete;
        loop_context& operator=(loop_context const&) = delete;
    };

    ////////////////////////////////////////////////////////////////////////////
    /// No-op tracing-region scope in the APEX backend.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] region
    {
        /// Constructs a no-op region scope.
        constexpr explicit region(
            loop_context&, region_init_data const&, std::size_t) noexcept
        {
        }
    };

    ////////////////////////////////////////////////////////////////////////////
    /// No-op event marker in the APEX backend.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] mark_event
    {
        /// Constructs a no-op event marker.
        constexpr explicit mark_event(char const*) noexcept {}
    };

    ////////////////////////////////////////////////////////////////////////////
    /// Initialization data for a fiber tracing region.
    HPX_CXX_CORE_EXPORT struct fiber_region_init_data
    {
    };

    /// No-op fiber-region scope in the APEX backend.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] fiber_region
    {
        /// Constructs a no-op fiber region scope.
        constexpr explicit fiber_region(
            fiber_region_init_data const&, std::size_t) noexcept
        {
        }
    };

    /// Scoped region for the background thread of a worker. It runs in every
    /// round of the scheduling loop, mostly without anything to do, so its
    /// fiber is entered only once it opens a zone.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] background_fiber_region
    {
        /// Constructs a no-op background fiber region scope.
        constexpr explicit background_fiber_region(
            fiber_region_init_data const&, std::size_t) noexcept
        {
        }
    };

    ////////////////////////////////////////////////////////////////////////////
    /// No-op fiber-suspension scope in the APEX backend.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] fiber_suspend_region
    {
        /// Constructs a no-op suspension scope.
        constexpr explicit fiber_suspend_region(char const*) noexcept {}
    };

    ////////////////////////////////////////////////////////////////////////////
    /// No-op background-work scope in the APEX backend.
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] background_work_region
    {
        /// Constructs a no-op background-work scope.
        constexpr explicit background_work_region(std::size_t = 0) noexcept {}
    };

    ////////////////////////////////////////////////////////////////////////////
    /// \cond NOINTERNAL
    HPX_CXX_CORE_EXPORT struct [[maybe_unused]] lock_context
    {
        constexpr explicit lock_context(
            char const* = nullptr, void const* = nullptr) noexcept
        {
        }
        constexpr explicit lock_context(
            char const*, char const*, void const* = nullptr) noexcept
        {
        }

        constexpr bool before_lock() const noexcept
        {
            return false;
        }

        constexpr void after_lock() const noexcept {}

        constexpr void after_try_lock(bool) const noexcept {}

        constexpr void before_unlock() const noexcept {}

        constexpr void after_unlock() const noexcept {}
    };
    /// \endcond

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
    HPX_CXX_CORE_EXPORT constexpr void set_thread_name(char const*) noexcept {}

    ////////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT constexpr char const* rename_region(
        char const*) noexcept
    {
        return nullptr;
    }

    ////////////////////////////////////////////////////////////////////////////
    /// Holds the APEX task wrapper used for task timing.
    HPX_CXX_CORE_EXPORT struct task_timer_data
    {
        /// Task wrapper used by APEX.
        std::shared_ptr<util::external_timer::task_wrapper> data;

        task_timer_data() noexcept = default;

        /// Constructs timer data from an APEX task wrapper.
        explicit task_timer_data(
            std::shared_ptr<util::external_timer::task_wrapper> data) noexcept
          : data(HPX_MOVE(data))
        {
        }

        /// Returns the stored APEX task wrapper.
        operator std::shared_ptr<util::external_timer::task_wrapper>()
            const noexcept
        {
            return data;
        }

        /// Returns whether a task wrapper is present.
        bool valid() const noexcept
        {
            return static_cast<bool>(data);
        }
    };

    namespace detail {

        HPX_CXX_CORE_EXPORT struct task_timer_data_access
        {
            static std::shared_ptr<util::external_timer::task_wrapper> get(
                task_timer_data const& timer_data) noexcept
            {
                return timer_data.data;
            }
        };

    }    // namespace detail

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT task_timer_data create_task_timer(
        threads::thread_description const& description,
        std::uint32_t parent_locality_id,
        threads::thread_id const& parent_task);

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void update_task_timer(
        task_timer_data& timer, char const* new_name);

    /// \cond NOINTERNAL
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT scoped_task_timer
    {
        explicit scoped_task_timer(task_timer_data data) noexcept;
        ~scoped_task_timer();

        scoped_task_timer(scoped_task_timer const&) = delete;
        scoped_task_timer& operator=(scoped_task_timer const&) = delete;

        void stop() noexcept;
        void yield() noexcept;

        template <typename T, typename State>
        void handle_post_execution(T* thrdptr, State s) noexcept
        {
            if (s == State::terminated || s == State::deleted)
            {
                stop();
                thrdptr->set_timer_data({});
            }
            else
            {
                yield();
            }
        }

    private:
        bool stopped_;
        task_timer_data data_;
    };
    /// \endcond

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

    /// \brief Producer-side signal: future state fulfilled (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT constexpr void future_fulfilled(
        void const*, char const* = nullptr) noexcept
    {
    }

    /// \brief Producer-side signal: future exception set (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT constexpr void future_exception_set(
        void const*, char const* = nullptr) noexcept
    {
    }

    /// \brief Consumer-side signal: continuation started (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT constexpr void continuation_run(
        void const* = nullptr) noexcept
    {
    }

    /// \brief Consumer-side signal: continuation finished (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT constexpr void continuation_finished(
        void const* = nullptr) noexcept
    {
    }

    /// \brief Consumer-side signal: handle_on_completed fired (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT constexpr void handle_on_completed_fired(
        void const* = nullptr) noexcept
    {
    }

    /// \brief Signal emitted when a worker thread steals a task from another worker.
    HPX_CXX_CORE_EXPORT constexpr void work_stolen(
        std::size_t, std::size_t, void const*, char const* = nullptr) noexcept
    {
    }

    /// \brief Frame boundary marker (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT constexpr void frame_mark(
        char const* = nullptr) noexcept
    {
    }

    HPX_CXX_CORE_EXPORT constexpr void os_thread_sleep(std::size_t) noexcept {}

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void tracing_init(char const* name,
        int argc, char** argv, std::uint32_t rank = 0, std::uint32_t size = 1,
        std::string_view version_info = {});

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void tracing_finalize();

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void register_thread(char const* name);

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void create_counter(
        std::string const& full_name, std::string const& short_name) noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void sample_counter(
        std::string const& name, std::string const& short_name,
        double value) noexcept;

    /// \brief Parcel-send signal: parcel handed to parcelport (APEX shim).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void send_parcel(std::uint64_t tag_msb,
        std::uint64_t tag_lsb, std::uint64_t size,
        std::uint64_t target_locality_id) noexcept;

    /// \brief Parcel-receive signal: parcel arrived (APEX shim).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void recv_parcel(std::uint64_t tag_msb,
        std::uint64_t tag_lsb, std::uint64_t source_locality_id) noexcept;

    /// \brief Parcel-scheduled signal: action entered local scheduler
    ///        (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_scheduled(
        std::uint64_t tag_msb, std::uint64_t tag_lsb,
        std::uint64_t source_locality_id,
        std::uint64_t source_thread_id) noexcept;

    /// \brief Parcel-created signal: parcel initialized for sending
    ///        (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_created(
        std::uint64_t tag_msb, std::uint64_t tag_lsb, char const* action_name,
        std::uint64_t target_locality_id,
        std::uint64_t parent_thread_id) noexcept;

    /// \brief Parcel-action-done signal: direct action of a received parcel
    ///        has run (no-op stub for APEX).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void parcel_action_done(
        std::uint64_t tag_msb, std::uint64_t tag_lsb) noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_enable_parent_task_handler(
        enable_parent_task_handler_type f);

}    // namespace hpx::tracing
