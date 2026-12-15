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

/// \file hpx/process_local/shell_path.hpp
/// \page hpx::process::shell_path
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// Returns the path of the shell (/bin/sh on POSIX systems, the value of
    /// COMSPEC on Windows).
    ///
    /// \throws hpx::exception (\a hpx::error::invalid_status) if the shell
    ///         couldn't be found.
    HPX_CORE_EXPORT filesystem::path shell_path();

    /// Returns the path of the shell. Errors are reported in \a ec instead
    /// of being thrown (unless \a ec is \a hpx::throws).
    ///
    /// \param ec   Receives the error, if the shell couldn't be found.
    HPX_CORE_EXPORT filesystem::path shell_path(hpx::error_code& ec);
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/shell_path.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::shell_path;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/shell_path.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::shell_path;
}    // namespace hpx::process
#endif

#endif    // DOXYGEN
