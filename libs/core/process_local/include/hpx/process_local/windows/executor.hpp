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
// (process_handle, and the deprecated aliases that code including this
// header got before the rename)
#include <hpx/process_local/child.hpp>

#include <cstdlib>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <memory>
#include <vector>
#endif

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
#if (_WIN32_WINNT >= 0x0600)
            // only the list this executor made: one an initializer gave is
            // that initializer's to delete
            if (own_attribute_list != nullptr)
                ::DeleteProcThreadAttributeList(own_attribute_list);
#endif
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

        // after the setup by all initializers, so it doesn't depend on their
        // order
        struct call_on_CreateProcess_prepare
        {
            executor& e_;

            explicit call_on_CreateProcess_prepare(executor& e)
              : e_(e)
            {
            }

            template <typename Arg>
            void operator()(Arg& arg) const
            {
                if constexpr (requires { arg.on_CreateProcess_prepare(e_); })
                    arg.on_CreateProcess_prepare(e_);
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

        // Calls on_launch_error of an initializer that has one (see
        // initializer_base::on_launch_error)
        struct call_on_launch_error
        {
            executor& e_;

            explicit call_on_launch_error(executor& e)
              : e_(e)
            {
            }

            template <typename Arg>
            void operator()(Arg& arg) const noexcept
            {
                if constexpr (requires { arg.on_launch_error(e_); })
                    arg.on_launch_error(e_);
            }
        };

        // Starts the child. If the launch fails, also by an exception of an
        // initializer, the initializers get on_launch_error once all other
        // hooks are done, before the exception (if any) reaches the caller.
        template <typename... Ts>
        process_handle operator()(Ts&&... ts)
        {
            bool started = false;
            try
            {
                process_handle h = launch(started, ts...);
                if (!started)
                {
                    // CreateProcess failed, and no initializer threw for it
                    (call_on_launch_error(*this)(ts), ...);
                }
                return h;
            }
            catch (...)
            {
                (call_on_launch_error(*this)(ts), ...);
                throw;
            }
        }

    private:
        template <typename... Ts>
        process_handle launch(bool& started, Ts&... ts)
        {
            (call_on_CreateProcess_setup(*this)(ts), ...);
            (call_on_CreateProcess_prepare(*this)(ts), ...);

            // a failure to give the child this process's standard handles,
            // or to limit what it inherits to them, is reported as a
            // failure of the launch (GetLastError is that of the call that
            // failed)
            if (!use_std_handles() || !inherit_std_handles_only() ||
                !::CreateProcess(search_exe ? nullptr : exe, cmd_line,
                    proc_attrs, thread_attrs, inherit_handles, creation_flags,
                    env, work_dir, &startup_info, &proc_info))
            {
                (call_on_CreateProcess_error(*this)(ts), ...);
            }
            else
            {
                started = true;
                try
                {
                    (call_on_CreateProcess_success(*this)(ts), ...);
                }
                catch (...)
                {
                    // The launch fails, so the caller gets no handle of the
                    // child: it is ended, and its handles are closed, rather
                    // than left running out of anybody's control. An
                    // initializer that waits for the child to start
                    // (wait_on_latch) relies on it: a child the launch has
                    // failed for doesn't run anymore.
                    end_child();
                    throw;
                }
            }

            return process_handle(proc_info);
        }

        // ends the child of a launch that failed after the child was started,
        // and closes its handles (see operator())
        void end_child() noexcept
        {
            // An initializer that ended the child already closed its handles
            // and reset them (process_group::started). Don't touch them
            // again: INVALID_HANDLE_VALUE is also the pseudo handle of this
            // process, TerminateProcess would end the launching process.
            if (proc_info.hProcess == INVALID_HANDLE_VALUE ||
                proc_info.hProcess == nullptr)
            {
                return;
            }

            ::TerminateProcess(proc_info.hProcess, EXIT_FAILURE);
            ::WaitForSingleObject(proc_info.hProcess, INFINITE);
            ::CloseHandle(proc_info.hThread);
            ::CloseHandle(proc_info.hProcess);
            proc_info.hThread = INVALID_HANDLE_VALUE;
            proc_info.hProcess = INVALID_HANDLE_VALUE;
        }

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
            return true;
        }

        // A child that gets standard handles (STARTF_USESTDHANDLES)
        // inherits those and nothing else (PROC_THREAD_ATTRIBUTE_HANDLE_LIST):
        // a handle this process made inheritable for another child, for
        // instance the end of a pipe that another thread is starting a
        // child with, isn't inherited as well and so can't keep that pipe
        // open. The initializers that set standard handles make them
        // inheritable but leave inherit_handles alone; an initializer that
        // sets inherit_handles itself gets every inheritable handle, as
        // before. So does one that gives the child an attribute list of its
        // own (startup_info_ex.lpAttributeList), which is passed on as it
        // is: a list can't be added to once it was set up, and the
        // attributes it has must not be lost. False if the list can't be
        // set up.
        bool inherit_std_handles_only()
        {
            if (!(startup_info.dwFlags & STARTF_USESTDHANDLES) ||
                inherit_handles)
            {
                return true;
            }
#if (_WIN32_WINNT >= 0x0600)
            if (startup_info_ex.lpAttributeList != nullptr)
            {
                inherit_handles = TRUE;
                return true;
            }
#endif

            // the distinct handles to pass on (stdout and stderr can be
            // the same, which the list must not contain twice)
            for (HANDLE const h : {startup_info.hStdInput,
                     startup_info.hStdOutput, startup_info.hStdError})
            {
                if (h != nullptr && h != INVALID_HANDLE_VALUE &&
                    std::find(inherited.begin(), inherited.end(), h) ==
                        inherited.end())
                {
                    inherited.push_back(h);
                }
            }
            if (inherited.empty())
                return true;    // all closed: nothing to inherit

#if (_WIN32_WINNT >= 0x0600)
            SIZE_T size = 0;
            ::InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
            attribute_list.reset(new char[size]);
            auto const list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(
                attribute_list.get());
            if (!::InitializeProcThreadAttributeList(list, 1, 0, &size))
                return false;
            own_attribute_list = list;    // deleted by ~executor

            if (!::UpdateProcThreadAttribute(list, 0,
                    PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(),
                    inherited.size() * sizeof(HANDLE), nullptr, nullptr))
            {
                return false;
            }
            startup_info_ex.lpAttributeList = list;
            creation_flags |= EXTENDED_STARTUPINFO_PRESENT;
#endif
            inherit_handles = TRUE;
            return true;
        }

        // the handles the child inherits, and the attribute list that names
        // them (inherit_std_handles_only); all live until the launch is
        // over. own_attribute_list is set once the list was initialized,
        // which ~executor deletes.
        std::vector<HANDLE> inherited;
        std::unique_ptr<char[]> attribute_list;
#if (_WIN32_WINNT >= 0x0600)
        LPPROC_THREAD_ATTRIBUTE_LIST own_attribute_list = nullptr;
#endif

    public:
        LPCTSTR exe;
        // the program is left to CreateProcess's search, as it reads the
        // first word of cmd_line, even if exe is set (run_exe_from_path)
        bool search_exe = false;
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
