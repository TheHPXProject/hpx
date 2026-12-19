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

/// \file hpx/process_local/process_handle.hpp
/// \page hpx::process::process_handle
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// The handle of an operating system process started by
    /// \a hpx::process::execute. It identifies the process for
    /// \a hpx::process::wait_for_exit and \a hpx::process::terminate. On
    /// POSIX systems it holds the process id (\a pid), on Windows the
    /// PROCESS_INFORMATION of the process (whose handles it closes when it is
    /// destroyed; it can be moved, not copied, and \a native_handle()
    /// returns the handle of the process).
    ///
    /// \note This type was called \a hpx::process::child before. That name
    ///       is deprecated, but it stays the name of the class until the end
    ///       of the deprecation period (this one is an alias of it), so that
    ///       code that declares it with \c struct or \c class still
    ///       compiles. On Windows its member function \c process_handle()
    ///       is a deprecated name of \a native_handle(). It isn't the client
    ///       of the process component, \a hpx::components::process::child,
    ///       which refers to a process that can be controlled from any
    ///       locality.
    class process_handle;
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/process_handle.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::process_handle;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/process_handle.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::process_handle;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
