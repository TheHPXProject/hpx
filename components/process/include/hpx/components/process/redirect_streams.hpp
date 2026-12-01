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

        // Forwards what the child writes into the pipe (source) to the
        // standard output or error of the locality caller, until the end of
        // the pipe; closes source then.
        HPX_PROCESS_EXPORT hpx::future<void> forward_output(
            pipe_handle source, std_stream which, hpx::id_type const& caller);

        // Writes the standard input of the locality caller, line by line,
        // into the pipe (sink) until its end or until the child no longer
        // reads; closes sink then.
        HPX_PROCESS_EXPORT void forward_input(
            pipe_handle sink, hpx::id_type const& caller);

        HPX_PROCESS_EXPORT void close_pipe_handle(pipe_handle h) noexcept;

#if defined(HPX_WINDOWS)
        HPX_PROCESS_EXPORT void make_inheritable(pipe_handle h);
        using initializer_base =
            hpx::process::windows::initializers::initializer_base;
#else
        using initializer_base =
            hpx::process::posix::initializers::initializer_base;
#endif

        // the pipe while the child is started, then the forwarding of its
        // output; shared by the copies of an initializer
        struct redirect_state
        {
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

            // the forwarding of the child's output (none for its input,
            // which is not waited for)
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
                make_inheritable(child_end);

                // the child gets all three standard handles of the startup
                // info: the ones not redirected are those of this process
                auto& info = e.startup_info;
                if (info.hStdInput == nullptr)
                    info.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
                if (info.hStdOutput == nullptr)
                    info.hStdOutput = ::GetStdHandle(STD_OUTPUT_HANDLE);
                if (info.hStdError == nullptr)
                    info.hStdError = ::GetStdHandle(STD_ERROR_HANDLE);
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
            void on_CreateProcess_success(WindowsExecutor&) const
            {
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

            // in this process, once the child has its end
            void start_forwarding() const
            {
                close_pipe_handle(child_end_handle());
                if constexpr (is_input)
                {
                    forward_input(state_->pipe->sink, caller_);
                }
                else
                {
                    state_->forwarding =
                        forward_output(state_->pipe->source, Which, caller_);
                }
                state_->pipe.reset();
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
    /// input (std::cin) of the locality that calls execute, until its end or
    /// until the child no longer reads. Note: a read of std::cin still
    /// waiting for a line keeps that locality from shutting down.
    using redirect_stdin = detail::redirect<detail::std_stream::input>;
}    // namespace hpx::components::process

#include <hpx/config/warnings_suffix.hpp>
