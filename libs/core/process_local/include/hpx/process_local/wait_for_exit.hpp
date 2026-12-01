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

/// \file hpx/process_local/wait_for_exit.hpp
/// \page hpx::process::wait_for_exit
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// Waits until the given child process has exited.
    ///
    /// \param p    The child process (see \a hpx::process::execute).
    ///
    /// \returns    The exit code of the child process.
    ///
    /// \throws hpx::exception (\a hpx::error::invalid_status) if waiting
    ///         for the child failed.
    template <typename Process>
    int wait_for_exit(Process const& p);

    /// Waits until the given child process has exited. Errors are reported
    /// in \a ec instead of being thrown (unless \a ec is \a hpx::throws).
    ///
    /// \param p    The child process (see \a hpx::process::execute).
    /// \param ec   Receives the error, if waiting for the child failed.
    ///
    /// \returns    The exit code of the child process (-1 if waiting for
    ///             it failed).
    template <typename Process>
    int wait_for_exit(Process const& p, hpx::error_code& ec);
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/wait_for_exit.hpp>

namespace hpx::process {

    using windows::wait_for_exit;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/wait_for_exit.hpp>

namespace hpx::process {

    using posix::wait_for_exit;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
