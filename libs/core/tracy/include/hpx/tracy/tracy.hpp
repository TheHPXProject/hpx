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
#include <string>
#endif

namespace hpx::tracy {

    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_thread_name(
        char const* name) noexcept;

    // Wrappers so the tracing backend header needs no Tracy headers, and
    // so these are exported from hpx_core on Windows.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool is_profiler_connected() noexcept;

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
        HPX_CORE_EXPORT void leave_fiber() noexcept;

    }    // namespace detail

    HPX_CXX_CORE_EXPORT struct fiber_region
    {
        explicit fiber_region(char const* fiber_name,
            char const* zone_name = nullptr, std::size_t const color = 0,
            bool const enabled = true) noexcept
          : active(enabled)
        {
            if (active)
            {
                detail::enter_fiber(fiber_name, zone_name, color);
            }
        }

        ~fiber_region() noexcept
        {
            if (active)
            {
                detail::leave_fiber();
            }
        }

    private:
        bool active;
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

}    // namespace hpx::tracy

#endif
