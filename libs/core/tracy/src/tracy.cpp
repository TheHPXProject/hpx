//  Copyright (c) 2026 Hartmut Kaiser
//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TRACY)
#include <hpx/tracy/tracy.hpp>
#include <hpx/tracy/tracy_tls.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include <tracy/Tracy.hpp>
#include <tracy/TracyC.h>

namespace hpx::tracy {

    namespace {

        // Tracy keys a plot by the address of its name and reads the name
        // later, so it must stay valid and be the same for the same name.
        // The set is never freed, as Tracy can still read names during exit.
        char const* plot_name(std::string const& name)
        {
            struct names_type
            {
                std::mutex mtx;
                std::unordered_set<std::string> names;
            };
            static names_type* const names = new names_type;

            std::lock_guard<std::mutex> l(names->mtx);
            return names->names.insert(name).first->c_str();
        }
    }    // namespace

    void set_thread_name(char const* name) noexcept
    {
        ::tracy::SetThreadName(name);
    }

    namespace detail {

        // constinit: zones can be opened before main, by other static objects
        constinit std::atomic<bool> enabled{true};

        bool is_profiler_connected() noexcept
        {
            return ___tracy_connected() != 0;
        }
    }    // namespace detail

    void emit_appinfo(char const* text, std::size_t size) noexcept
    {
        TracyCAppInfo(text, size);
    }

    char const* fiber_name(char const* description, void const* id) noexcept
    try
    {
        // Tracy reads the name later from its own thread, without this lock.
        // That is safe: a stored string is never changed, moved or freed, even
        // when the set or the map grows.
        struct names_type
        {
            // Not an HPX lock: this runs in the scheduling loop, with no HPX
            // thread for hpx::mutex to suspend, HPX spinlocks emit Tracy lock
            // events, and either would make hpx_tracy depend on modules that
            // depend on it. It is held for one insert, once per task.
            std::mutex mtx;
            std::unordered_set<std::string> names;
            std::unordered_map<std::string, std::string> long_names;
        };
        static names_type* const names = new names_type;

        // Tracy sends a name with a 16-bit length and asserts or cuts it
        // above that, and its UI can't show long names anyway.
        constexpr std::size_t max_description = 256;

        char suffix[32];
        std::snprintf(suffix, sizeof(suffix), "_%p", id);
        std::size_t const size = std::strlen(description);
        std::string name(description, size);
        name += suffix;

        std::lock_guard<std::mutex> l(names->mtx);
        if (size < max_description)
        {
            return names->names.insert(HPX_MOVE(name)).first->c_str();
        }

        // A long description is cut to max_description bytes ending in a
        // number no other cut name has, so two descriptions with the same
        // start still get different names, and no cut name equals a short one.
        // The map is keyed by the full name, so a task keeps its cut name.
        auto it = names->long_names.find(name);
        if (it == names->long_names.end())
        {
            std::string const number =
                "~" + std::to_string(names->long_names.size());
            std::string cut(description, max_description - number.size());
            cut += number;
            cut += suffix;
            it = names->long_names.emplace(HPX_MOVE(name), HPX_MOVE(cut)).first;
        }
        return it->second.c_str();
    }
    catch (...)
    {
        // Fiber naming runs in the scheduler and cannot propagate errors.
        std::terminate();
    }

    namespace detail {

        // Expose Tracy fibers support
        HPX_CORE_EXPORT void enter_fiber(char const* fiber_name,
            char const* zone_name, std::size_t color) noexcept
        {
            // Mark TLS so rename_region is a no-op inside the fiber and
            // push_zone counts the zones it opens there.
            set_in_fiber(true);

            // Switch Tracy's zone stack to this fiber. Tracy drops the event
            // if the profiler has disconnected meanwhile. The fiber counts as
            // recorded only if the same connection was there before and after.
            // This isn't about hpx::tracy::enable, which could change between.
            auto const connection = []() noexcept -> std::uint64_t {
                return detail::is_profiler_connected() ?
                    ::tracy::GetProfiler().ConnectionId() :
                    0;
            };
            std::uint64_t const before = connection();
            ::TracyFiberEnter(fiber_name);
            set_fiber_connection(before == connection() ? before : 0);

            // Open a zone on the fiber's zone stack - this makes the fiber
            // track visible in Tracy as a colored bar labeled with zone_name.
            start_fiber_zone(zone_name, static_cast<std::uint32_t>(color));
        }

        namespace {

            struct pending_fiber_data
            {
                char const* fiber_name = nullptr;
                char const* zone_name = nullptr;
                std::size_t color = 0;
                bool entered = false;
            };

            // Not inlined, and with a fence, see tracy_tls.cpp
            HPX_NOINLINE pending_fiber_data& pending_fiber() noexcept
            {
                HPX_COMPILER_FENCE;
                thread_local pending_fiber_data pending;
                return pending;
            }

            void leave_current_fiber() noexcept
            {
                // Close the fiber zone BEFORE leaving the fiber context, so
                // that TracyCZoneEnd goes to the fiber's zone stack, not the
                // OS thread's.
                stop_fiber_zone();

                if (is_fiber_recorded())
                {
                    ::TracyFiberLeave;
                }
                set_in_fiber(false);
            }
        }    // namespace

        HPX_CORE_EXPORT void set_pending_fiber(char const* fiber_name,
            char const* zone_name, std::size_t color) noexcept
        {
            pending_fiber() = {fiber_name, zone_name, color, false};
        }

        HPX_CORE_EXPORT bool is_fiber_pending() noexcept
        {
            pending_fiber_data const& pending = pending_fiber();
            return pending.fiber_name != nullptr && !pending.entered;
        }

        HPX_CORE_EXPORT void enter_pending_fiber() noexcept
        {
            if (is_fiber_pending())
            {
                pending_fiber_data& pending = pending_fiber();
                pending.entered = true;
                enter_fiber(
                    pending.fiber_name, pending.zone_name, pending.color);
            }
        }

        HPX_CORE_EXPORT bool make_fiber_pending() noexcept
        {
            pending_fiber_data& pending = pending_fiber();
            if (pending.fiber_name == nullptr || !pending.entered)
            {
                return false;
            }
            leave_current_fiber();
            pending.entered = false;
            return true;
        }

        HPX_CORE_EXPORT void leave_fiber() noexcept
        {
            bool const never_entered = is_fiber_pending();
            pending_fiber() = {};
            if (!never_entered)
            {
                leave_current_fiber();
            }
        }

    }    // namespace detail

    // Create a new plot in Tracy
    void create_counter(char const* name) noexcept
    {
        ::TracyPlotConfig(
            name, ::tracy::PlotFormatType::Number, true, false, 0);
    }

    void create_counter(std::string const& name) noexcept
    {
        create_counter(plot_name(name));
    }

    // Pass a plot value to Tracy
    void sample_value(char const* name, double const value) noexcept
    {
        ::TracyPlot(name, value);
    }

    void sample_value(std::string const& name, double const value) noexcept
    {
        sample_value(plot_name(name), value);
    }

    void message(
        char const* text, std::size_t size, std::uint32_t color) noexcept
    {
        // A call stack on every message slows down programs with many tasks, so
        // it is opt-in. A nonzero depth marks the message as having a call
        // stack even when Tracy cannot capture one, which a Debug Tracy server
        // asserts on.
#if defined(HPX_HAVE_TRACING_MESSAGE_CALLSTACKS) && !defined(TRACY_NO_CALLSTACK)
        constexpr std::int32_t callstack_depth = 10;
#else
        constexpr std::int32_t callstack_depth = 0;
#endif
        if (color == 0)
        {
            TracyCMessageS(text, size, callstack_depth);
        }
        else
        {
            TracyCMessageCS(text, size, color, callstack_depth);
        }
    }

    void frame_mark(char const* name) noexcept
    {
        if (name && name[0] != '\0')
        {
            TracyCFrameMarkNamed(name);
        }
        else
        {
            TracyCFrameMark;
        }
    }

    // All of a timeline goes through Tracy's serial queue: the one of a thread
    // would allow for zones to overtake the creation of their context.
    device_timeline::device_timeline(char const* name) noexcept
      : context(static_cast<std::uint8_t>(::tracy::GetGpuCtxCounter().fetch_add(
            1, std::memory_order_relaxed)))
    {
        // Tracy adds its own time when it gets this: from here on it knows how
        // the two clocks relate
        auto const now = std::chrono::steady_clock::now().time_since_epoch();
        ___tracy_gpu_new_context_data data = {};
        data.gpuTime =
            std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
        data.period = 1.0f;    // nanoseconds for a tick
        data.context = context;
        data.type = static_cast<std::uint8_t>(::tracy::GpuContextType::Custom);
        ___tracy_emit_gpu_new_context_serial(data);

        ___tracy_gpu_context_name_data name_data = {};
        name_data.context = context;
        name_data.name = name;
        name_data.len = static_cast<std::uint16_t>(std::strlen(name));
        ___tracy_emit_gpu_context_name_serial(name_data);
    }

    void device_timeline::zone(char const* name, std::uint64_t const begin,
        std::uint64_t const end) noexcept
    {
        auto const time = [this](std::uint64_t const t) noexcept {
            ___tracy_gpu_time_data data = {};
            data.gpuTime = static_cast<std::int64_t>(t);
            data.queryId = next_query++;
            data.context = context;
            ___tracy_emit_gpu_time_serial(data);
        };

        std::size_t const size = std::strlen(name);
        ___tracy_gpu_zone_begin_data begin_data = {};
        begin_data.srcloc = ___tracy_alloc_srcloc_name(
            0, "device", 6, name, size, name, size, 0);
        begin_data.queryId = next_query;
        begin_data.context = context;
        ___tracy_emit_gpu_zone_begin_alloc_serial(begin_data);
        time(begin);

        ___tracy_gpu_zone_end_data end_data = {};
        end_data.queryId = next_query;
        end_data.context = context;
        ___tracy_emit_gpu_zone_end_serial(end_data);
        time(end);
    }
}    // namespace hpx::tracy

#endif
