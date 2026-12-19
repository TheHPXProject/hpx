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
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <utility>
#endif

namespace hpx::process::windows {

    // The handle of a process started by execute: its PROCESS_INFORMATION,
    // whose handles it closes. (It was called child before, see
    // hpx/process_local/child.hpp.)
    HPX_CXX_CORE_EXPORT class process_handle
    {
    public:
        PROCESS_INFORMATION proc_info;

        process_handle() noexcept
        {
            std::memset(&proc_info, '\0', sizeof(PROCESS_INFORMATION));
            proc_info.hProcess = INVALID_HANDLE_VALUE;
            proc_info.hThread = INVALID_HANDLE_VALUE;
        }

        explicit process_handle(const PROCESS_INFORMATION& pi) noexcept
          : proc_info(pi)
        {
        }

        ~process_handle()
        {
            if (proc_info.hProcess != INVALID_HANDLE_VALUE)
                ::CloseHandle(proc_info.hProcess);
            if (proc_info.hThread != INVALID_HANDLE_VALUE)
                ::CloseHandle(proc_info.hThread);
        }

        process_handle(process_handle&& c) noexcept
          : proc_info(c.proc_info)
        {
            c.proc_info.hProcess = INVALID_HANDLE_VALUE;
            c.proc_info.hThread = INVALID_HANDLE_VALUE;
        }

        process_handle& operator=(process_handle&& c) noexcept
        {
            if (this != &c)
            {
                if (proc_info.hProcess != INVALID_HANDLE_VALUE)
                    ::CloseHandle(proc_info.hProcess);
                if (proc_info.hThread != INVALID_HANDLE_VALUE)
                    ::CloseHandle(proc_info.hThread);

                proc_info = c.proc_info;
                c.proc_info.hProcess = INVALID_HANDLE_VALUE;
                c.proc_info.hThread = INVALID_HANDLE_VALUE;
            }
            return *this;
        }

        // the handle of the process (a member can't have the name of its
        // class, this was process_handle() before the class was renamed)
        constexpr HANDLE native_handle() const noexcept
        {
            return proc_info.hProcess;
        }
    };
}    // namespace hpx::process::windows

#endif
