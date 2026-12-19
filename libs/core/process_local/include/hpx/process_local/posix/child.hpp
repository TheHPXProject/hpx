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

    // The handle of a process started by execute: its process id. Its name
    // is process_handle now (see process_handle.hpp), an alias of this class.
    // The class keeps the old name, which is deprecated, until the end of the
    // deprecation period: an alias can't be named in an elaborated type
    // specifier, so code that declares `struct hpx::process::posix::child`
    // would break if child were the alias.
    HPX_CXX_CORE_EXPORT struct child
    {
        pid_t pid;

        child()
          : pid(0)
        {
        }
        explicit child(pid_t p)
          : pid(p)
        {
        }
    };

}    // namespace hpx::process::posix

#endif
