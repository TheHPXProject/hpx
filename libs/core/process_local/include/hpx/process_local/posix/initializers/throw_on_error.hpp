// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/process_local/posix/initializers/initializer_base.hpp>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <array>
#include <string>
#include <system_error>
#endif

namespace hpx::process::posix::initializers {

    namespace detail {
        struct throw_on_error_test_access;
    }

    HPX_CXX_CORE_EXPORT class throw_on_error : public initializer_base
    {
        using error_report = std::array<int, 2>;
        static constexpr auto error_report_size = 2 * sizeof(int);

        static std::string extract_error_string(int code)
        {
            return std::generic_category().message(code);
        }

        // Closes a descriptor of the pipe, unless it is closed already, and
        // marks it as closed: each one is closed exactly once, by the
        // initializer callback that is done with it or else by the destructor
        // (async-signal-safe, also used in the child between fork and exec).
        static void close_fd(int& fd) noexcept
        {
            if (fd != -1)
            {
                ::close(fd);
                fd = -1;
            }
        }

        void close_pipe() const noexcept
        {
            close_fd(fds_[0]);
            close_fd(fds_[1]);
        }

        static void wait_for_child(pid_t pid) noexcept
        {
            while (::waitpid(pid, nullptr, 0) == -1 && errno == EINTR)
            {
            }
        }

        template <typename Executor>
        static void terminate_and_wait_for_child(Executor const& e) noexcept
        {
            if (e.child_pid > 0)
            {
#if defined(__linux__)
                if constexpr (requires { e.child_handle; })
                    e.child_handle->signal(e.child_pid, SIGKILL);
                else
#endif
                    ::kill(e.child_pid, SIGKILL);
                wait_for_child(e.child_pid);
            }
        }

        static bool set_close_on_exec(int fd) noexcept
        {
            int flags;
            do
            {
                flags = ::fcntl(fd, F_GETFD);
            } while (flags == -1 && errno == EINTR);

            if (flags == -1)
            {
                return false;
            }

            int result;
            do
            {
                result = ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
            } while (result == -1 && errno == EINTR);
            return result != -1;
        }

        static auto read_error_report(
            int fd, error_report& report, std::size_t offset) noexcept
        {
            auto* const data = reinterpret_cast<char*>(report.data());

            // The destination and requested size stay within the array.
            // flawfinder: ignore
            return ::read(fd, data + offset, error_report_size - offset);
        }

        template <class PosixExecutor>
        static char const* error_operation(int origin) noexcept
        {
            using error_origin = typename PosixExecutor::error_origin;
            switch (static_cast<error_origin>(origin))
            {
            case error_origin::chdir:
                return "chdir(2)";
            case error_origin::execve:
                return "execve(2)";
            case error_origin::none:
            case error_origin::setup:
                return "child process setup";
            }
            return "child process setup";
        }

        template <class PosixExecutor, typename Read>
        void on_fork_success_impl(PosixExecutor& e, Read&& read_some) const
        {
            close_fd(fds_[1]);
            error_report report{};
            std::size_t bytes_read = 0;
            int read_error = 0;
            while (bytes_read != error_report_size)
            {
                auto const remaining = error_report_size - bytes_read;
                auto const count = read_some(fds_[0], report, bytes_read);
                if (count > 0)
                {
                    auto const count_size = static_cast<std::size_t>(count);
                    if (count_size > remaining)
                    {
                        read_error = EIO;
                        break;
                    }
                    bytes_read += count_size;
                }
                else if (count == 0)
                {
                    break;
                }
                else if (errno != EINTR)
                {
                    read_error = errno;
                    break;
                }
            }
            close_fd(fds_[0]);

            // The child is collected below before the launch fails: its pid
            // may belong to another process then, so the executor is told
            // that there is no child to end anymore (child_pid is -1).
            if (bytes_read == error_report_size)
            {
                wait_for_child(e.child_pid);
                e.child_pid = -1;
                HPX_THROW_EXCEPTION(hpx::error::kernel_error,
                    "throw_on_error::on_fork_success", "{} failed: {}",
                    error_operation<PosixExecutor>(report[1]),
                    extract_error_string(report[0]));
            }
            else if (read_error != 0)
            {
                terminate_and_wait_for_child(e);
                e.child_pid = -1;
                HPX_THROW_EXCEPTION(hpx::error::kernel_error,
                    "throw_on_error::on_fork_success", "read(2) failed: {}",
                    extract_error_string(read_error));
            }
            else if (bytes_read != 0)
            {
                wait_for_child(e.child_pid);
                e.child_pid = -1;
                HPX_THROW_EXCEPTION(hpx::error::kernel_error,
                    "throw_on_error::on_fork_success",
                    "incomplete child error report");
            }
        }

    public:
        throw_on_error() = default;

        // A copy has no pipe of its own: the pipe belongs to the launch that
        // made it (only an initializer without one is copied, before the
        // launch, or sent to another locality).
        throw_on_error(throw_on_error const&) noexcept
          : initializer_base()
        {
        }

        throw_on_error& operator=(throw_on_error const& rhs) noexcept
        {
            if (this != &rhs)
                close_pipe();
            return *this;
        }

        // The pipe is closed if the launch didn't get to the callbacks that
        // close it: an initializer after this one may throw from its
        // on_fork_setup (wait_on_latch does if its name is taken), and the
        // executor then neither forks nor calls on_fork_error.
        ~throw_on_error()
        {
            close_pipe();
        }

        template <class PosixExecutor>
        void on_fork_setup(PosixExecutor&) const
        {
            // (a pipe left from an earlier launch with this object that
            // failed in its setup)
            close_pipe();

#if defined(linux) || defined(__linux) || defined(__linux__) ||                \
    defined(__FreeBSD__)
            if (::pipe2(fds_, O_CLOEXEC) == -1)
            {
                int const error = errno;
                fds_[0] = fds_[1] = -1;
                HPX_THROW_EXCEPTION(hpx::error::kernel_error,
                    "throw_on_error::on_fork_setup", "pipe2(2) failed: {}",
                    extract_error_string(error));
            }
#else
            if (::pipe(fds_) == -1)
            {
                int const error = errno;
                fds_[0] = fds_[1] = -1;
                HPX_THROW_EXCEPTION(hpx::error::kernel_error,
                    "throw_on_error::on_fork_setup", "pipe(2) failed: {}",
                    extract_error_string(error));
            }
            if (!set_close_on_exec(fds_[0]) || !set_close_on_exec(fds_[1]))
            {
                int const error = errno;
                close_pipe();

                HPX_THROW_EXCEPTION(hpx::error::kernel_error,
                    "throw_on_error::on_fork_setup", "fcntl(2) failed: {}",
                    extract_error_string(error));
            }
#endif
        }

        template <class PosixExecutor>
        void on_fork_error(PosixExecutor&) const
        {
            int const error = errno;
            close_pipe();

            HPX_THROW_EXCEPTION(hpx::error::kernel_error,
                "throw_on_error::on_fork_error", "fork(2) failed: {}",
                extract_error_string(error));
        }

        template <class PosixExecutor>
        void on_fork_success(PosixExecutor& e) const
        {
            on_fork_success_impl(
                e, [](int fd, error_report& report, std::size_t offset) {
                    return read_error_report(fd, report, offset);
                });
        }

        template <class PosixExecutor>
        void on_exec_setup(PosixExecutor&) const
        {
            close_fd(fds_[0]);
        }

        template <class PosixExecutor>
        void on_exec_error(PosixExecutor& e) const
        {
            error_report const report{
                {e.exec_error, static_cast<int>(e.exec_error_origin)}};
            while (::write(fds_[1], report.data(), error_report_size) == -1 &&
                errno == EINTR)
                ;
            close_fd(fds_[1]);
        }

    private:
        friend struct detail::throw_on_error_test_access;
        friend class hpx::serialization::access;

        template <typename Archive>
        void serialize(Archive&, unsigned const)
        {
        }

        // the pipe through which the child reports a failure to start, -1
        // for an end that is closed (or not open yet)
        mutable int fds_[2] = {-1, -1};
    };

}    // namespace hpx::process::posix::initializers

#endif
