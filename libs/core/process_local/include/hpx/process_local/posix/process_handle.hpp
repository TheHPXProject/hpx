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
#include <sys/types.h>

namespace hpx::process::posix {

    // The handle of a process started by execute: its process id. (It was
    // called child before, see hpx/process_local/child.hpp.)
    HPX_CXX_CORE_EXPORT struct process_handle
    {
        pid_t pid;

        process_handle()
          : pid(0)
        {
        }
        explicit process_handle(pid_t p)
          : pid(p)
        {
        }
    };

}    // namespace hpx::process::posix

#endif
