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

/// \file hpx/process_local/create_pipe.hpp
/// \page hpx::process::create_pipe
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// Creates an anonymous pipe, for instance to connect it to a standard
    /// stream of a child process.
    ///
    /// \returns    The new pipe (see \a hpx::process::pipe).
    ///
    /// \throws hpx::exception (\a hpx::error::invalid_status) if the pipe
    ///         couldn't be created.
    HPX_CORE_EXPORT pipe create_pipe();

    /// Creates an anonymous pipe. Errors are reported in \a ec instead of
    /// being thrown (unless \a ec is \a hpx::throws).
    ///
    /// \param ec   Receives the error, if the pipe couldn't be created.
    ///
    /// \returns    The new pipe (see \a hpx::process::pipe).
    HPX_CORE_EXPORT pipe create_pipe(hpx::error_code& ec);
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/create_pipe.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::create_pipe;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/create_pipe.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::create_pipe;
}    // namespace hpx::process
#endif

#endif    // DOXYGEN
