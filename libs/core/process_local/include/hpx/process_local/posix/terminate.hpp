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

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>

#include <cerrno>
#include <signal.h>

namespace hpx::process::posix {

    namespace detail {
        template <class Process>
        int kill_child(Process const& p) noexcept
        {
#if defined(__linux__)
            if constexpr (requires { p.handle->signal(p.pid, SIGKILL); })
            {
                if (p.handle)
                    return p.handle->signal(p.pid, SIGKILL);
            }
#endif
            if (p.pid <= 0)
            {
                errno = ESRCH;
                return -1;
            }
            return ::kill(p.pid, SIGKILL);
        }
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <class Process>
    void terminate(Process const& p)
    {
        if (detail::kill_child(p) == -1)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::terminate", "kill(2) failed");
        }
    }

    HPX_CXX_CORE_EXPORT template <class Process>
    void terminate(Process const& p, hpx::error_code& ec)
    {
        if (detail::kill_child(p) == -1)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status, "process::terminate",
                "kill(2) failed");
        }
        else
        {
            ec = hpx::make_success_code();
        }
    }

}    // namespace hpx::process::posix

#endif
