// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/process_local/posix/initializers/initializer_base.hpp>
#include <unistd.h>

namespace hpx::process::posix::initializers {

    HPX_CXX_CORE_EXPORT template <class FileDescriptor>
    class bind_fd_ : public initializer_base
    {
    public:
        bind_fd_(int id, FileDescriptor const& fd)
          : id_(id)
          , fd_(fd)
        {
        }

        template <class PosixExecutor>
        void on_exec_setup(PosixExecutor& e) const
        {
            ::dup2(fd_.handle(), id_);
            if (id_ == STDIN_FILENO)
                e.binds_stdin = true;
        }

    private:
        int id_;
        FileDescriptor fd_;
    };

    HPX_CXX_CORE_EXPORT template <class FileDescriptor>
    bind_fd_<FileDescriptor> bind_fd(int id, FileDescriptor const& fd)
    {
        return bind_fd_<FileDescriptor>(id, fd);
    }

}    // namespace hpx::process::posix::initializers

#endif
