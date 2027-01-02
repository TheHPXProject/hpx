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

namespace hpx::process::posix::initializers {

    HPX_CXX_CORE_EXPORT template <class IOService>
    class notify_io_service_ : public initializer_base
    {
    public:
        explicit notify_io_service_(IOService& io_service)
          : io_service_(io_service)
        {
        }

        template <class PosixExecutor>
        void on_fork_setup(PosixExecutor&) const
        {
            io_service_.notify_fork(IOService::fork_prepare);
            prepared_ = true;
        }

        template <class PosixExecutor>
        void on_fork_success(PosixExecutor&) const
        {
            notify_parent();
        }

        // A launch that failed after fork_prepare was sent may not have
        // called on_fork_success (a failed fork doesn't, nor does a launch
        // that an earlier initializer has failed): the parent is notified
        // here then, so that the sequence of notifications is complete.
        template <class PosixExecutor>
        void on_launch_error(PosixExecutor&) const noexcept
        {
            try
            {
                notify_parent();
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (...)
            {
                // on_launch_error must not throw, the launch fails anyway
            }
        }

        template <class PosixExecutor>
        void on_exec_setup(PosixExecutor&) const
        {
            io_service_.notify_fork(IOService::fork_child);
        }

    private:
        // notifies the parent once for each fork_prepare
        void notify_parent() const
        {
            if (prepared_)
            {
                prepared_ = false;
                io_service_.notify_fork(IOService::fork_parent);
            }
        }

        IOService& io_service_;

        // whether fork_prepare was sent and fork_parent not yet (the
        // executor calls the hooks of a launch on one thread, in order)
        mutable bool prepared_ = false;
    };

    HPX_CXX_CORE_EXPORT template <class IOService>
    notify_io_service_<IOService> notify_io_service(IOService& io_service)
    {
        return notify_io_service_<IOService>(io_service);
    }

}    // namespace hpx::process::posix::initializers

#endif
