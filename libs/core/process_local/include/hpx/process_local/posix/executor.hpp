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

#if !defined(HPX_WINDOWS)
// (process_handle, and the deprecated aliases that code including this
// header got before the rename)
#include <hpx/process_local/child.hpp>

#include <cerrno>
#include <cstdlib>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#endif

#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace hpx::process::posix {

    HPX_CXX_CORE_EXPORT struct executor
    {
        enum class error_origin
        {
            none,
            setup,
            chdir,
            execve
        };

        executor()
          : exe(nullptr)
          , cmd_line(nullptr)
          , env(nullptr)
        {
        }

        struct call_on_fork_setup
        {
            executor& e_;

            explicit call_on_fork_setup(executor& e)
              : e_(e)
            {
            }

            template <class Arg>
            void operator()(Arg const& arg) const
            {
                arg.on_fork_setup(e_);
            }
        };

        struct call_on_fork_error
        {
            executor& e_;

            explicit call_on_fork_error(executor& e)
              : e_(e)
            {
            }

            template <class Arg>
            void operator()(Arg& arg) const
            {
                arg.on_fork_error(e_);
            }
        };

        struct call_on_fork_success
        {
            executor& e_;

            explicit call_on_fork_success(executor& e)
              : e_(e)
            {
            }

            template <class Arg>
            void operator()(Arg& arg) const
            {
                arg.on_fork_success(e_);
            }
        };

        struct call_on_exec_setup
        {
            executor& e_;

            explicit call_on_exec_setup(executor& e)
              : e_(e)
            {
            }

            template <class Arg>
            void operator()(Arg& arg) const
            {
                if (e_.exec_error == 0)
                {
                    e_.exec_error_origin = error_origin::setup;
                    arg.on_exec_setup(e_);
                    if (e_.exec_error == 0)
                    {
                        e_.exec_error_origin = error_origin::none;
                    }
                }
            }
        };

        // after the setup by all initializers, so it doesn't depend on their
        // order
        struct call_on_exec_prepare
        {
            executor& e_;

            explicit call_on_exec_prepare(executor& e)
              : e_(e)
            {
            }

            template <class Arg>
            void operator()(Arg& arg) const
            {
                if constexpr (requires { arg.on_exec_prepare(e_); })
                {
                    if (e_.exec_error == 0)
                    {
                        arg.on_exec_prepare(e_);
                        if (e_.exec_error != 0)
                            e_.exec_error_origin = error_origin::setup;
                    }
                }
            }
        };

        struct call_on_exec_error
        {
            executor& e_;

            explicit call_on_exec_error(executor& e)
              : e_(e)
            {
            }

            template <class Arg>
            void operator()(Arg& arg) const
            {
                arg.on_exec_error(e_);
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

            template <class Arg>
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
            try
            {
                process_handle h = launch(ts...);
                if (child_pid <= 0)
                {
                    // fork failed, and no initializer threw for it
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
        process_handle launch(Ts&... ts)
        {
#if defined(__linux__)
            child_handle = std::make_shared<process_handle::pid_handle>();
#endif
            (call_on_fork_setup(*this)(ts), ...);

#if defined(__linux__)
            pid_t const pid = child_handle->fork_child();
#else
            pid_t const pid = ::fork();
#endif
            if (pid == -1)
            {
                (call_on_fork_error(*this)(ts), ...);

                // No child was started: the success hooks don't run, an
                // initializer waiting for the child to start (wait_on_latch)
                // would wait forever. The initializers get on_launch_error
                // instead (see operator()).
                child_pid = -1;
                return process_handle(pid);
            }

            if (pid == 0)
            {
                exec_error = 0;
                exec_error_origin = error_origin::none;
                (call_on_exec_setup(*this)(ts), ...);
                (call_on_exec_prepare(*this)(ts), ...);
                if (exec_error == 0)
                {
                    exec_error_origin = error_origin::execve;
                    if (exe_candidates != nullptr)
                    {
                        exec_error = exec_candidates();
                    }
                    else
                    {
                        ::execve(exe, cmd_line, env);
                        exec_error = errno;
                    }
                }
                (call_on_exec_error(*this)(ts), ...);

                _exit(EXIT_FAILURE);
            }

            child_pid = pid;
            try
            {
                (call_on_fork_success(*this)(ts), ...);
            }
            catch (...)
            {
                // The launch fails, so the caller gets no handle of the child:
                // it is ended and collected, rather than left running out of
                // anybody's control. An initializer that waits for the child
                // to start (wait_on_latch) relies on it: a child the launch
                // has failed for doesn't run anymore. An initializer that has
                // collected the child already (throw_on_error, if the child
                // couldn't run the program) resets child_pid, as the pid may
                // belong to another process then.
                end_child();
                throw;
            }

            process_handle result(pid);
#if defined(__linux__)
            result.handle = child_handle;
#endif
            return result;
        }

        // ends and collects the child of a launch that failed after the
        // child was started (see operator())
        void end_child() noexcept
        {
            if (child_pid <= 0)
                return;    // collected already

#if defined(__linux__)
            child_handle->signal(child_pid, SIGKILL);
#else
            ::kill(child_pid, SIGKILL);
#endif
            while (::waitpid(child_pid, nullptr, 0) == -1 && errno == EINTR)
            {
            }
            child_pid = -1;
        }

        // In the child: the candidates in their order, as execvp(3) tries
        // them; the next one after one that isn't there or can't be run
        // (the error of the last, or EACCES if one was there but couldn't be
        // run), none after another error. Only async-signal-safe calls.
        int exec_candidates() const noexcept
        {
            bool denied = false;
            int error = ENOENT;
            for (char const* const* p = exe_candidates; *p != nullptr; ++p)
            {
                ::execve(*p, cmd_line, env);
                error = errno;
                switch (error)
                {
                case EACCES:
                    denied = true;
                    break;
                case ENOENT:
                case ENOTDIR:
                case ESTALE:
                case ENODEV:
                case ETIMEDOUT:
                    break;
                default:
                    return error;
                }
            }
            return denied ? EACCES : error;
        }

    public:
        char const* exe;
        // the programs to try instead of exe, in their order, ended by a
        // nullptr (run_exe_from_path)
        char const* const* exe_candidates = nullptr;
        // the name of the program if it is looked for (run_exe_from_path)
        char const* exe_name = nullptr;
        char** cmd_line;
        char** env;
        // the program runs on another host (on_host): start_in_dir gives its
        // directory there in work_dir, the child doesn't change to it
        bool remote = false;
        char const* work_dir = nullptr;
        // an initializer connected the standard input
        bool binds_stdin = false;
        // Preserve child setup errors until the error initializers report them.
        int exec_error = 0;
        error_origin exec_error_origin = error_origin::none;
        // the child once it was started; an initializer that collects it
        // (throw_on_error) resets this to -1
        pid_t child_pid = -1;
#if defined(__linux__)
        std::shared_ptr<process_handle::pid_handle> child_handle;
#endif
    };

}    // namespace hpx::process::posix

#endif
