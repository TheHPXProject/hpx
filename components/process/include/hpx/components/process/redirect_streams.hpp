//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/components/process/redirect_streams.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/serialization.hpp>

#include <hpx/components/process/export_definitions.hpp>

#include <memory>
#include <optional>

#if !defined(HPX_WINDOWS)
#include <fcntl.h>
#include <unistd.h>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::components::process {

    namespace detail {

        // the standard stream a redirection connects (its file descriptor
        // on POSIX systems)
        enum class std_stream : int
        {
            input = 0,
            output = 1,
            error = 2
        };

        using pipe_handle = decltype(hpx::process::pipe::source);

        // what the input forwarding knows of the child: on Windows a handle
        // of its process (the forwarding closes it), unused on POSIX systems
        // (where the pipe shows whether the child still reads)
#if defined(HPX_WINDOWS)
        using child_handle = HANDLE;
#else
        using child_handle = int;
#endif

        // The forwardings are HPX threads (the runtime waits for them and
        // can stop them); they don't block in the pipe's reads and writes but
        // pause between them.

        // Forwards what the child writes into the pipe (source) to the
        // standard output or error of the locality caller, until the end of
        // the pipe; closes source then. The future reports an error of the
        // forwarding.
        HPX_PROCESS_EXPORT hpx::future<void> forward_output(
            pipe_handle source, std_stream which, hpx::id_type const& caller);

        // Writes the standard input of the locality caller, line by line,
        // into the pipe (sink) until its end, until the child no longer
        // reads or until it has exited; closes sink (and child) then. The
        // forwarding isn't waited for: the future is valid only if it
        // couldn't start, and then holds the error (for wait_for_exit).
        HPX_PROCESS_EXPORT hpx::future<void> forward_input(
            pipe_handle sink, hpx::id_type const& caller, child_handle child);

        HPX_PROCESS_EXPORT void close_pipe_handle(pipe_handle h) noexcept;

#if defined(HPX_WINDOWS)
        HPX_PROCESS_EXPORT void make_inheritable(pipe_handle h);
        // a handle of the child's process for the input forwarding (only
        // for waiting for it), null if it can't be had
        HPX_PROCESS_EXPORT child_handle duplicate_child_handle(
            child_handle process);
        using initializer_base =
            hpx::process::windows::initializers::initializer_base;
#else
        using initializer_base =
            hpx::process::posix::initializers::initializer_base;
#endif

        // the pipe while the child is started, then the forwarding of its
        // output; shared by the copies of an initializer. A pipe still here
        // when the last copy goes (the start failed without reaching the
        // error hooks, for instance when another initializer threw) is
        // closed.
        struct redirect_state
        {
            redirect_state() = default;
            redirect_state(redirect_state const&) = delete;
            redirect_state& operator=(redirect_state const&) = delete;

            ~redirect_state()
            {
                if (pipe)
                {
                    close_pipe_handle(pipe->source);
                    close_pipe_handle(pipe->sink);
                }
            }

            std::optional<hpx::process::pipe> pipe;
            hpx::future<void> forwarding;
        };

        template <std_stream Which>
        class redirect : public initializer_base
        {
            static constexpr bool is_input = Which == std_stream::input;

        public:
            // redirects to the standard streams of the calling locality
            redirect()
              : caller_(hpx::find_here())
            {
            }

            // the forwarding of the child's output (for its input, which is
            // not waited for, only an error that kept it from starting)
            [[nodiscard]] hpx::future<void> forwarding() const
            {
                return HPX_MOVE(state_->forwarding);
            }

#if defined(HPX_WINDOWS)
            template <typename WindowsExecutor>
            void on_CreateProcess_setup(WindowsExecutor& e) const
            {
                state_->pipe.emplace(hpx::process::create_pipe());
                pipe_handle const child_end = child_end_handle();
                make_inheritable(child_end);    // throws if it can't be

                // the child gets all three standard handles of the startup
                // info: the ones no initializer set (the executor starts
                // them as INVALID_HANDLE_VALUE) are those of this process,
                // made inheritable (a child gets only inheritable handles)
                auto& info = e.startup_info;
                auto const fallback = [](HANDLE& h, DWORD which) {
                    if (h != nullptr && h != INVALID_HANDLE_VALUE)
                        return;
                    h = ::GetStdHandle(which);
                    if (h != nullptr && h != INVALID_HANDLE_VALUE)
                    {
                        ::SetHandleInformation(
                            h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
                    }
                };
                fallback(info.hStdInput, STD_INPUT_HANDLE);
                fallback(info.hStdOutput, STD_OUTPUT_HANDLE);
                fallback(info.hStdError, STD_ERROR_HANDLE);
                info.dwFlags |= STARTF_USESTDHANDLES;

                if constexpr (Which == std_stream::input)
                    info.hStdInput = child_end;
                else if constexpr (Which == std_stream::output)
                    info.hStdOutput = child_end;
                else
                    info.hStdError = child_end;
                e.inherit_handles = true;
            }

            template <typename WindowsExecutor>
            void on_CreateProcess_success(WindowsExecutor& e) const
            {
                if constexpr (is_input)
                    start_forwarding(
                        duplicate_child_handle(e.proc_info.hProcess));
                else
                    start_forwarding();
            }

            template <typename WindowsExecutor>
            void on_CreateProcess_error(WindowsExecutor&) const
            {
                close_pipe();
            }
#else
            template <typename PosixExecutor>
            void on_fork_setup(PosixExecutor&) const
            {
                // close-on-exec (see create_pipe): a child another thread
                // starts meanwhile doesn't keep the pipe open
                state_->pipe.emplace(hpx::process::create_pipe());
            }

            // in the child, between fork and exec
            template <typename PosixExecutor>
            void on_exec_setup(PosixExecutor&) const
            {
                int const target = static_cast<int>(Which);
                int const child_end = child_end_handle();
                if (child_end != target)
                    ::dup2(child_end, target);

                // the stream the child gets stays open across exec (dup2
                // doesn't copy the flag, but the end may already be it)
                ::fcntl(target, F_SETFD, 0);

                if (state_->pipe->source != target)
                    ::close(state_->pipe->source);
                if (state_->pipe->sink != target)
                    ::close(state_->pipe->sink);
            }

            template <typename PosixExecutor>
            void on_fork_success(PosixExecutor&) const
            {
                start_forwarding();
            }

            template <typename PosixExecutor>
            void on_fork_error(PosixExecutor&) const
            {
                close_pipe();
            }
#endif

        private:
            // the child reads its input from the pipe's source and writes
            // its output into the pipe's sink
            [[nodiscard]] pipe_handle child_end_handle() const
            {
                return is_input ? state_->pipe->source : state_->pipe->sink;
            }

            // in this process, once the child has its end: the pipe's ends
            // leave the state first (each is closed exactly once: the
            // child's here, the other by the forwarding, which owns it)
            void start_forwarding(child_handle child = child_handle()) const
            {
                pipe_handle const child_end = child_end_handle();
                hpx::process::pipe const p = *state_->pipe;
                state_->pipe.reset();

                close_pipe_handle(child_end);
                if constexpr (is_input)
                {
                    state_->forwarding = forward_input(p.sink, caller_, child);
                }
                else
                {
                    state_->forwarding =
                        forward_output(p.source, Which, caller_);
                }
            }

            void close_pipe() const
            {
                if (state_->pipe)
                {
                    close_pipe_handle(state_->pipe->source);
                    close_pipe_handle(state_->pipe->sink);
                    state_->pipe.reset();
                }
            }

            friend class hpx::serialization::access;

            template <typename Archive>
            void serialize(Archive& ar, unsigned)
            {
                // clang-format off
                ar & caller_;
                // clang-format on
            }

            hpx::id_type caller_;
            std::shared_ptr<redirect_state> state_ =
                std::make_shared<redirect_state>();
        };
    }    // namespace detail

    /// An initializer of \a hpx::components::process::execute that redirects
    /// the standard output of the child process to the standard output
    /// (std::cout) of the locality that calls execute.
    using redirect_stdout = detail::redirect<detail::std_stream::output>;

    /// An initializer of \a hpx::components::process::execute that redirects
    /// the standard error of the child process to the standard error
    /// (std::cerr) of the locality that calls execute.
    using redirect_stderr = detail::redirect<detail::std_stream::error>;

    /// An initializer of \a hpx::components::process::execute that feeds the
    /// standard input of the child process, line by line, from the standard
    /// input (std::cin) of the locality that calls execute, until its end,
    /// until the child no longer reads, or until it has exited. std::cin is
    /// read by a thread of its own, one line at a time as the child asks for
    /// them; a read still waiting for a line keeps nothing from shutting
    /// down. A line that arrives after the child has gone, or that a child
    /// could no longer take because it exited, is kept for the next child
    /// redirecting its input, so it is lost for other readers of std::cin.
    using redirect_stdin = detail::redirect<detail::std_stream::input>;
}    // namespace hpx::components::process

#include <hpx/config/warnings_suffix.hpp>
