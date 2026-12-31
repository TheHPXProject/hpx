//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TRACY)

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <string>
#endif

namespace hpx::tracy {

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_thread_name(
        char const* name) noexcept;

    // Wrappers so the tracing backend header needs no Tracy headers, and
    // so these are exported from hpx_core on Windows.
    namespace detail {

        // Set by enable. A variable, not a function, so that a zone that isn't
        // recorded costs a load and a branch where it is, and no call.
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT extern std::atomic<bool> enabled;

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool
        is_profiler_connected() noexcept;
    }    // namespace detail

    // Whether to record now: nothing is while recording is disabled, connected
    // or not. relaxed: nothing else depends on when a thread sees the change.
    HPX_CXX_CORE_EXPORT inline bool is_profiler_connected() noexcept
    {
        return detail::enabled.load(std::memory_order_relaxed) &&
            detail::is_profiler_connected();
    }

    HPX_CXX_CORE_EXPORT inline void enable(bool const value) noexcept
    {
        detail::enabled.store(value, std::memory_order_relaxed);
    }

    HPX_CXX_CORE_EXPORT [[nodiscard]] inline bool is_enabled() noexcept
    {
        return detail::enabled.load(std::memory_order_relaxed);
    }

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void emit_appinfo(
        char const* text, std::size_t size) noexcept;

    // Tracy keys a fiber by the address of its name and asks for the text
    // only once, later. This returns "<description>_<id>" from a set that is
    // never freed, so the same text always gets the same, valid address. A
    // description of 256 bytes or more is cut, with a number to keep it unique.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT char const* fiber_name(
        char const* description, void const* id) noexcept;

    namespace detail {

        HPX_CORE_EXPORT void enter_fiber(char const* fiber_name,
            char const* zone_name = nullptr, std::size_t color = 0) noexcept;
        // Also forgets a fiber that is still pending
        HPX_CORE_EXPORT void leave_fiber() noexcept;

        // The fiber to enter once the task needs it (enter_pending_fiber)
        HPX_CORE_EXPORT void set_pending_fiber(char const* fiber_name,
            char const* zone_name, std::size_t color) noexcept;
        HPX_CORE_EXPORT void enter_pending_fiber() noexcept;
        HPX_CORE_EXPORT bool is_fiber_pending() noexcept;

        // Leaves a fiber that was entered on demand until the task needs it
        // again. Returns false, and does nothing, for any other fiber.
        HPX_CORE_EXPORT bool make_fiber_pending() noexcept;

        // Set while a worker runs a task that could have a fiber but was
        // switched in while no profiler was connected. If one connects
        // meanwhile, the zones the task opens are left out until then.
        HPX_CORE_EXPORT void set_in_task_without_fiber(bool) noexcept;

    }    // namespace detail

    HPX_CXX_CORE_EXPORT struct fiber_region
    {
        // is_stackless: the task never has a fiber. As it never suspends, its
        // zones can go on the row of the worker.
        // on_demand: enter the fiber only once the task opens a zone, or ends
        // or continues one it has opened earlier.
        explicit fiber_region(char const* fiber_name,
            char const* zone_name = nullptr, std::size_t const color = 0,
            bool const enabled = true, bool const is_stackless = false,
            bool const on_demand = false) noexcept
          : active(enabled)
          , without_fiber(!enabled && !is_stackless)
        {
            if (active)
            {
                if (on_demand)
                {
                    detail::set_pending_fiber(fiber_name, zone_name, color);
                }
                else
                {
                    detail::enter_fiber(fiber_name, zone_name, color);
                }
            }
            else if (without_fiber)
            {
                detail::set_in_task_without_fiber(true);
            }
        }

        ~fiber_region() noexcept
        {
            if (active)
            {
                detail::leave_fiber();
            }
            else if (without_fiber)
            {
                detail::set_in_task_without_fiber(false);
            }
        }

        fiber_region(fiber_region const&) = delete;
        fiber_region(fiber_region&&) = delete;
        fiber_region& operator=(fiber_region const&) = delete;
        fiber_region& operator=(fiber_region&&) = delete;

    private:
        bool active;
        bool without_fiber;
    };

    // Tracy reads a plot name after the call returns, so a char const* name
    // must stay valid for the whole run, like a string literal. The
    // std::string overloads keep their own copy of the name.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void create_counter(
        char const* name) noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void create_counter(
        std::string const& name) noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void sample_value(
        char const* name, double value) noexcept;
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void sample_value(
        std::string const& name, double value) noexcept;

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void message(
        char const* text, std::size_t size, std::uint32_t color) noexcept;

    /// \brief Emit a frame boundary marker in Tracy.
    ///
    /// \param name Optional name for the named frame boundary.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void frame_mark(
        char const* name = nullptr) noexcept;

    // A timeline of its own for a device, what Tracy calls a GPU context. The
    // times are nanoseconds of std::chrono::steady_clock, converted by the
    // caller from the device's clock. Zones must come in the order of their
    // times, and from one thread at a time.
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT device_timeline
    {
        explicit device_timeline(char const* name) noexcept;

        device_timeline(device_timeline const&) = delete;
        device_timeline(device_timeline&&) = delete;
        device_timeline& operator=(device_timeline const&) = delete;
        device_timeline& operator=(device_timeline&&) = delete;

        // Tracy can't end a context, it stays in the recording
        ~device_timeline() = default;

        void zone(
            char const* name, std::uint64_t begin, std::uint64_t end) noexcept;

    private:
        // only pairs an event with its time, so it may start again at 0
        std::uint16_t next_query = 0;
        std::uint8_t context;
    };

}    // namespace hpx::tracy

#endif
