//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(__linux__)
#include <hpx/process_local/posix/child.hpp>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <poll.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace hpx::process::posix {

    child::pid_handle::~pid_handle()
    {
        if (fd_ >= 0)
            ::close(fd_);
    }

#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    namespace {
        bool exchange_byte(int socket, char& byte, bool send) noexcept
        {
            ssize_t n;
            do
            {
                n = send ? ::send(socket, &byte, 1, MSG_NOSIGNAL) :
                           ::recv(socket, &byte, 1, 0);
            } while (n == -1 && errno == EINTR);
            return n == 1;
        }

        int await_acknowledgement(int socket, int pidfd) noexcept
        {
            // Another fork can inherit the socket and keep it open after
            // this child dies. The pidfd becomes readable on child exit.
            pollfd fds[] = {{socket, POLLIN, 0}, {pidfd, POLLIN, 0}};
            int ready;
            do
            {
                ready = ::poll(fds, 2, -1);
            } while (ready == -1 && errno == EINTR);

            if (ready == -1)
                return errno;

            char ack = 0;
            return ready > 0 && (fds[0].revents & POLLIN) != 0 &&
                    exchange_byte(socket, ack, false) && ack == 1 ?
                0 :
                ESRCH;
        }

        // Signal a child through its pidfd. A seccomp filter may allow
        // opening and probing a pidfd, but deny the signal itself. The id
        // (negative for a group) is used then, but only while the child
        // hasn't been collected: it can't belong to another process before.
        // Another thread collecting the child between the check and the kill
        // can't be excluded, the alternative is not to stop the child at all.
        // Only async-signal-safe calls.
        int send_signal(int fd, pid_t id, int sig, unsigned flags) noexcept
        {
            if (::syscall(SYS_pidfd_send_signal, fd, sig, nullptr, flags) == 0)
                return 0;

            int const error = errno;
            if (error == ESRCH)
                return -1;

            // P_PIDFD, older C libraries don't define it
            constexpr auto id_type = static_cast<idtype_t>(3);
            siginfo_t info = {};
            if (::waitid(id_type, static_cast<id_t>(fd), &info,
                    WEXITED | WNOHANG | WNOWAIT) != 0)
            {
                errno = error;
                return -1;
            }
            return ::kill(id, sig);
        }
    }    // namespace
#endif

    pid_t child::pid_handle::fork_child() noexcept
    {
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
        int pair[2];
        if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) == -1)
            return -1;

        pid_t const pid = ::fork();
        if (pid == -1)
        {
            int const error = errno;
            ::close(pair[0]);
            ::close(pair[1]);
            errno = error;
            return -1;
        }
        if (pid == 0)
        {
            ::close(pair[0]);
            char ack = 0;
            if (!exchange_byte(pair[1], ack, false) ||
                (ack != 0 && !exchange_byte(pair[1], ack, true)) ||
                !exchange_byte(pair[1], ack, false) || ack != 1)
                ::_exit(1);
            ::close(pair[1]);
            return 0;
        }

        ::close(pair[1]);
        fd_ = static_cast<int>(::syscall(SYS_pidfd_open, pid, 0U));
        error_ = fd_ < 0 ? errno : 0;
        if (fd_ < 0 && error_ != ENOSYS)
        {
            // The child has not entered any user setup yet. Refuse the
            // launch if the kernel supports pidfds but cannot provide one.
            ::shutdown(pair[0], SHUT_RDWR);
            ::close(pair[0]);
            while (::waitpid(pid, nullptr, 0) < 0 && errno == EINTR)
            {
            }
            errno = error_;
            return -1;
        }
        // The acknowledgement proves the original child was still alive
        // after pidfd_open, even when another thread reaps children.
        char ack = fd_ >= 0 ? 1 : 0;
        int error = !exchange_byte(pair[0], ack, true) ? EPIPE :
            fd_ >= 0 ? await_acknowledgement(pair[0], fd_) :
                       0;
        ack = 1;
        if (error == 0 && !exchange_byte(pair[0], ack, true))
            error = EPIPE;
        if (error != 0)
        {
            // No user setup runs before the final byte. Closing the channel
            // aborts the child without signalling an unconfirmed pidfd.
            ::shutdown(pair[0], SHUT_RDWR);
            ::close(pair[0]);
            while (::waitpid(pid, nullptr, 0) == -1 && errno == EINTR)
            {
            }
            if (fd_ >= 0)
                ::close(fd_);
            fd_ = -1;
            error_ = error;
            errno = error;
            return -1;
        }
        ::close(pair[0]);
        return pid;
#else
        return ::fork();
#endif
    }

    std::int64_t child::pid_handle::group_target(pid_t pid) const noexcept
    {
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
        if (fd_ >= 0)
        {
            // PIDFD_SIGNAL_PROCESS_GROUP (Linux 6.9). Probe the running
            // kernel, including when built with older UAPI headers. Older
            // kernels can signal the group by its id only. Keep the pidfd if
            // the probe fails for any other reason (e.g. a seccomp filter):
            // the id is used only until the child has been collected then
            // (see send_signal).
            if (::syscall(SYS_pidfd_send_signal, fd_, 0, nullptr, 4U) == -1 &&
                errno == EINVAL)
            {
                return pid;
            }
            return (static_cast<std::int64_t>(fd_) + 1) << 32 | pid;
        }
        if (error_ != ENOSYS)
            return 0;
#endif
        return pid;
    }

    int child::pid_handle::signal_group(std::int64_t target, int sig) noexcept
    {
        auto const pgid = static_cast<pid_t>(target & 0xffffffff);
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
        if (auto const fd = static_cast<int>(target >> 32); fd != 0)
            return send_signal(fd - 1, -pgid, sig, 4U);
#endif
        return ::kill(-pgid, sig);
    }

    int child::pid_handle::signal(pid_t pid, int sig) const noexcept
    {
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
        if (fd_ >= 0)
            return send_signal(fd_, pid, sig, 0U);
        if (error_ != ENOSYS)
        {
            errno = error_ != 0 ? error_ : ESRCH;
            return -1;
        }
#endif
        return ::kill(pid, sig);
    }
}    // namespace hpx::process::posix
#endif
