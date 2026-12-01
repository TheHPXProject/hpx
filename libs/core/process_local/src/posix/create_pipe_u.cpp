// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>

#include <hpx/process_local/posix/create_pipe.hpp>

#include <cerrno>

#include <fcntl.h>
#include <unistd.h>

namespace hpx::process::posix {

    namespace {

        // closes fd, keeping errno
        void close_keeping_errno(int fd) noexcept
        {
            int const saved = errno;
            ::close(fd);
            errno = saved;
        }

        // fd, moved above the standard descriptors (close-on-exec) if it is
        // one of them; -1 if it can't be moved (it is closed then)
        int above_std_fds(int fd) noexcept
        {
            if (fd > 2)
                return fd;
            int const moved = ::fcntl(fd, F_DUPFD_CLOEXEC, 3);
            close_keeping_errno(fd);
            return moved;
        }

        // Both ends are close-on-exec: a child gets a pipe only as a stream
        // bound to it (bind_stdin and the others dup2 it, and dup2 doesn't
        // copy the flag), not by inheriting it. A child that kept the other
        // end, its own or one another thread started meanwhile, would keep
        // the pipe from ever reaching its end. The flag is set atomically
        // with pipe2 where it exists; elsewhere (macOS) a child another
        // thread forks between pipe and fcntl can still inherit both ends.
        //
        // Neither end is a standard descriptor (0 to 2, free if this process
        // has closed them): a child's stream bound to one of them would
        // otherwise be closed in the child when another stream's pipe is
        // set up there.
        int open_pipe_fds(int (&fds)[2]) noexcept
        {
#if defined(__linux__) || defined(__FreeBSD__) || defined(__NetBSD__) ||       \
    defined(__OpenBSD__) || defined(__DragonFly__) || defined(__sun)
            if (::pipe2(fds, O_CLOEXEC) == -1)
                return -1;
#else
            if (::pipe(fds) == -1)
                return -1;
            if (::fcntl(fds[0], F_SETFD, FD_CLOEXEC) == -1 ||
                ::fcntl(fds[1], F_SETFD, FD_CLOEXEC) == -1)
            {
                close_keeping_errno(fds[0]);
                close_keeping_errno(fds[1]);
                return -1;
            }
#endif
            fds[0] = above_std_fds(fds[0]);
            fds[1] = above_std_fds(fds[1]);
            if (fds[0] == -1 || fds[1] == -1)
            {
                if (fds[0] != -1)
                    close_keeping_errno(fds[0]);
                if (fds[1] != -1)
                    close_keeping_errno(fds[1]);
                return -1;
            }
            return 0;
        }
    }    // namespace

    pipe create_pipe()
    {
        int fds[2];
        if (open_pipe_fds(fds) == -1)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "posix::create_pipe", "pipe(2) failed");
        }
        return pipe(fds[0], fds[1]);
    }

    pipe create_pipe(hpx::error_code& ec)
    {
        int fds[2] = {0, 0};
        if (open_pipe_fds(fds) == -1)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status, "posix::create_pipe",
                "pipe(2) failed");
        }
        else
        {
            ec = hpx::make_success_code();
        }
        return pipe(fds[0], fds[1]);
    }
}    // namespace hpx::process::posix

#endif
