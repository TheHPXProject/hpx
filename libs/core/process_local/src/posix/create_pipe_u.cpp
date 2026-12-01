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

#include <fcntl.h>
#include <unistd.h>

namespace hpx::process::posix {

    namespace {

        // Both ends are close-on-exec: a child gets a pipe only as a stream
        // bound to it (bind_stdin and the others dup2 it, and dup2 doesn't
        // copy the flag), not by inheriting it. A child that kept the other
        // end, its own or one another thread started meanwhile, would keep
        // the pipe from ever reaching its end.
        int open_pipe_fds(int (&fds)[2]) noexcept
        {
#if defined(__linux__)
            return ::pipe2(fds, O_CLOEXEC);
#else
            if (::pipe(fds) == -1)
                return -1;
            ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
            ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
            return 0;
#endif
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
