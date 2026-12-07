// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#endif
#include <cmath>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <optional>
#endif

namespace hpx::process::windows {

    HPX_CXX_CORE_EXPORT template <typename Process>
    int wait_for_exit(Process const& p)
    {
        if (::WaitForSingleObject(p.process_handle(), INFINITE) == WAIT_FAILED)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::wait_for_exit", "WaitForSingleObject() failed");
        }

        DWORD exit_code;
        if (!::GetExitCodeProcess(p.process_handle(), &exit_code))
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::wait_for_exit", "GetExitCodeProcess() failed");
        }
        return static_cast<int>(exit_code);
    }

    HPX_CXX_CORE_EXPORT template <typename Process>
    int wait_for_exit(Process const& p, hpx::error_code& ec)
    {
        DWORD exit_code = 1;

        if (::WaitForSingleObject(p.process_handle(), INFINITE) == WAIT_FAILED)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "process::wait_for_exit", "WaitForSingleObject() failed");
        }
        else if (!::GetExitCodeProcess(p.process_handle(), &exit_code))
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "process::wait_for_exit", "GetExitCodeProcess() failed");
        }
        else
        {
            ec = hpx::make_success_code();
        }
        return static_cast<int>(exit_code);
    }

    // Waits until the child has exited, without collecting it (the process
    // handle keeps its id in any case); false if waiting failed.
    HPX_CXX_CORE_EXPORT template <typename Process>
    bool wait_until_exited(Process const& p) noexcept
    {
        return ::WaitForSingleObject(p.process_handle(), INFINITE) ==
            WAIT_OBJECT_0;
    }

    // Waits at most rel_time (rounded up to whole milliseconds) for the child
    // to exit: its exit code, or none if it still runs.
    HPX_CXX_CORE_EXPORT template <typename Process, typename Rep,
        typename Period>
    std::optional<int> wait_for_exit_for(Process const& p,
        std::chrono::duration<Rep, Period> const& rel_time,
        hpx::error_code& ec = hpx::throws)
    {
        // bounded and rounded up to whole milliseconds in double, which
        // doesn't overflow (a conversion of the duration itself can, for
        // unusual periods)
        double const ms_wanted = std::ceil(
            std::chrono::duration<double, std::milli>(rel_time).count());
        DWORD wait_ms = 0;
        if (ms_wanted >= static_cast<double>(INFINITE - 1))
            wait_ms = INFINITE - 1;
        else if (ms_wanted > 0.0)
            wait_ms = static_cast<DWORD>(ms_wanted);

        DWORD const result = ::WaitForSingleObject(p.process_handle(), wait_ms);
        if (result == WAIT_TIMEOUT)
        {
            if (&ec != &hpx::throws)
                ec = hpx::make_success_code();
            return std::nullopt;
        }
        if (result == WAIT_FAILED)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "process::wait_for_exit_for", "WaitForSingleObject() failed");
            return std::nullopt;
        }

        DWORD exit_code = 1;
        if (!::GetExitCodeProcess(p.process_handle(), &exit_code))
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "process::wait_for_exit_for", "GetExitCodeProcess() failed");
            return std::nullopt;
        }

        if (&ec != &hpx::throws)
            ec = hpx::make_success_code();
        return static_cast<int>(exit_code);
    }
}    // namespace hpx::process::windows

#endif
