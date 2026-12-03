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
#include <hpx/process_local/windows/child.hpp>

namespace hpx::process::windows {

    HPX_CXX_CORE_EXPORT struct executor
    {
        executor()
          : exe(0)
          , cmd_line(0)
          , proc_attrs(0)
          , thread_attrs(0)    //-V730
          , inherit_handles(FALSE)
#if (_WIN32_WINNT >= 0x0600)
          , creation_flags(EXTENDED_STARTUPINFO_PRESENT)
#else
          , creation_flags(0)
#endif
          , env(0)
          , work_dir(0)
#if (_WIN32_WINNT >= 0x0600)
          , startup_info(startup_info_ex.StartupInfo)
#endif
          , proc_info{}
        {
#if (_WIN32_WINNT >= 0x0600)
            ZeroMemory(&startup_info_ex, sizeof(STARTUPINFOEX));
            startup_info.cb = sizeof(STARTUPINFOEX);
#else
            ZeroMemory(&startup_info, sizeof(STARTUPINFO));
            startup_info.cb = sizeof(STARTUPINFO);
#endif
            // the standard handles start as nullptr (not set by an
            // initializer); close_std* sets INVALID_HANDLE_VALUE
        }

        // the launch's duplicates of this process's standard handles are
        // closed when it is over (the child has its own copies once it was
        // started), also when an initializer threw
        ~executor()
        {
            for (HANDLE const h : std_handle_copies)
            {
                if (h != nullptr)
                    ::CloseHandle(h);
            }
        }

        executor(executor const&) = delete;
        executor(executor&&) = delete;
        executor& operator=(executor const&) = delete;
        executor& operator=(executor&&) = delete;

        struct call_on_CreateProcess_setup
        {
            executor& e_;

            explicit call_on_CreateProcess_setup(executor& e)
              : e_(e)
            {
            }

            template <typename Arg>
            void operator()(Arg& arg) const
            {
                arg.on_CreateProcess_setup(e_);
            }
        };

        struct call_on_CreateProcess_error
        {
            executor& e_;

            explicit call_on_CreateProcess_error(executor& e)
              : e_(e)
            {
            }

            template <typename Arg>
            void operator()(Arg& arg) const
            {
                arg.on_CreateProcess_error(e_);
            }
        };

        struct call_on_CreateProcess_success
        {
            executor& e_;

            explicit call_on_CreateProcess_success(executor& e)
              : e_(e)
            {
            }

            template <typename Arg>
            void operator()(Arg& arg) const
            {
                arg.on_CreateProcess_success(e_);
            }
        };

        template <typename... Ts>
        child operator()(Ts&&... ts)
        {
            (call_on_CreateProcess_setup(*this)(ts), ...);

            // a failure to give the child this process's standard handles
            // is reported as a failure of the launch (GetLastError is that
            // of DuplicateHandle)
            if (!use_std_handles() ||
                !::CreateProcess(exe, cmd_line, proc_attrs, thread_attrs,
                    inherit_handles, creation_flags, env, work_dir,
                    &startup_info, &proc_info))
            {
                (call_on_CreateProcess_error(*this)(ts), ...);
            }
            else
            {
                (call_on_CreateProcess_success(*this)(ts), ...);
            }

            return child(proc_info);
        }

    private:
        // With STARTF_USESTDHANDLES (set by an initializer that gave the
        // child a standard handle of its own, or closed one) the child gets
        // all three standard handles of the startup info. The ones no
        // initializer set are inheritable duplicates of this process's own
        // (which may not be inheritable, for instance a file it opened
        // itself), owned by the launch, so that this process's handles stay
        // as they are. They are made once all initializers have set theirs:
        // a stream an initializer replaced isn't passed on as well. False if
        // a duplicate can't be made.
        bool use_std_handles() noexcept
        {
            if (!(startup_info.dwFlags & STARTF_USESTDHANDLES))
                return true;
            return use_std_handle(startup_info.hStdInput, STD_INPUT_HANDLE,
                       std_handle_copies[0]) &&
                use_std_handle(startup_info.hStdOutput, STD_OUTPUT_HANDLE,
                    std_handle_copies[1]) &&
                use_std_handle(startup_info.hStdError, STD_ERROR_HANDLE,
                    std_handle_copies[2]);
        }

        bool use_std_handle(HANDLE& h, DWORD which, HANDLE& copy) noexcept
        {
            if (h != nullptr)
                return true;    // set or closed by an initializer

            HANDLE const own = ::GetStdHandle(which);
            if (own == nullptr || own == INVALID_HANDLE_VALUE)
            {
                h = own;    // this process has none either
                return true;
            }
            if (!::DuplicateHandle(::GetCurrentProcess(), own,
                    ::GetCurrentProcess(), &copy, 0, TRUE,
                    DUPLICATE_SAME_ACCESS))
            {
                copy = nullptr;
                return false;
            }
            h = copy;
            inherit_handles = TRUE;
            return true;
        }

    public:
        LPCTSTR exe;
        LPTSTR cmd_line;
        LPSECURITY_ATTRIBUTES proc_attrs;
        LPSECURITY_ATTRIBUTES thread_attrs;
        BOOL inherit_handles;
        DWORD creation_flags;
        LPVOID env;
        LPCTSTR work_dir;
#if (_WIN32_WINNT >= 0x0600)
        STARTUPINFOEX startup_info_ex;
        STARTUPINFO& startup_info;
#else
        STARTUPINFO startup_info;
#endif
        PROCESS_INFORMATION proc_info;
        // inheritable duplicates of this process's standard input, output
        // and error, made for this launch where no initializer gave the
        // child a handle of its own (use_std_handles)
        HANDLE std_handle_copies[3] = {nullptr, nullptr, nullptr};
    };
}    // namespace hpx::process::windows

#endif
