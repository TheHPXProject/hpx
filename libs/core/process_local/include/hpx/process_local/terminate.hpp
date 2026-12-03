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

/// \file hpx/process_local/terminate.hpp
/// \page hpx::process::terminate
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// Ends the given child process at once (SIGKILL on POSIX systems,
    /// TerminateProcess on Windows).
    ///
    /// \param p    The child process (see \a hpx::process::execute).
    ///
    /// \throws hpx::exception (\a hpx::error::invalid_status) if the child
    ///         couldn't be ended.
    template <typename Process>
    void terminate(Process const& p);

    /// Ends the given child process at once. Errors are reported in \a ec
    /// instead of being thrown (unless \a ec is \a hpx::throws).
    ///
    /// \param p    The child process (see \a hpx::process::execute).
    /// \param ec   Receives the error, if the child couldn't be ended.
    template <typename Process>
    void terminate(Process const& p, hpx::error_code& ec);
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/terminate.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::terminate;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/terminate.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::terminate;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
