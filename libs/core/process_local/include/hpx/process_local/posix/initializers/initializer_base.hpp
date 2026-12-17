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

namespace hpx::process::posix::initializers {

    HPX_CXX_CORE_EXPORT struct initializer_base
    {
        template <class PosixExecutor>
        void on_fork_setup(PosixExecutor&) const
        {
        }

        template <class PosixExecutor>
        void on_fork_error(PosixExecutor&) const
        {
        }

        template <class PosixExecutor>
        void on_fork_success(PosixExecutor&) const
        {
        }

        template <class PosixExecutor>
        void on_exec_setup(PosixExecutor&) const
        {
        }

        // in the child, after on_exec_setup of all initializers
        template <class PosixExecutor>
        void on_exec_prepare(PosixExecutor&) const
        {
        }

        template <class PosixExecutor>
        void on_exec_error(PosixExecutor&) const
        {
        }
    };

}    // namespace hpx::process::posix::initializers

#endif
