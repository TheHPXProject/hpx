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
/// \page hpx::process::wait_for_exit, hpx::process::wait_for_exit_for
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// Waits until the given child process has exited.
    ///
    /// \param p    The child process (see \a hpx::process::execute).
    ///
    /// \returns    The exit code of the child process. On POSIX systems a
    ///             child ended by a signal exits with 128 + the signal's
    ///             number.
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
    /// \returns    The exit code of the child process (on POSIX systems 128
    ///             + the signal's number for a child ended by a signal); if
    ///             waiting for it failed, \a ec says so and the value has no
    ///             meaning.
    template <typename Process>
    int wait_for_exit(Process const& p, hpx::error_code& ec);

    /// Waits at most the given time for the given child process to exit.
    /// Errors are reported in \a ec instead of being thrown (unless \a ec
    /// is \a hpx::throws).
    ///
    /// \param p        The child process (see \a hpx::process::execute).
    /// \param rel_time How long to wait at most (on Windows rounded up to
    ///                 whole milliseconds, on POSIX systems the child is
    ///                 checked at intervals of at most 10 ms).
    /// \param ec       Receives the error, if waiting for the child failed.
    ///
    /// \returns    The exit code of the child process if it exited in time,
    ///             otherwise (or if waiting for it failed) no value. On
    ///             POSIX systems a child ended by a signal exits with 128 +
    ///             the signal's number. A child that still runs can be ended
    ///             with \a hpx::process::terminate.
    template <typename Process, typename Rep, typename Period>
    std::optional<int> wait_for_exit_for(Process const& p,
        std::chrono::duration<Rep, Period> const& rel_time,
        hpx::error_code& ec = hpx::throws);

    /// Waits until the given child process has exited, without collecting
    /// its exit status: on POSIX systems the child's pid, and the id of a
    /// process group it leads (see \a hpx::process::process_group), can't
    /// be reused until \a hpx::process::wait_for_exit has collected it, so
    /// that what is left of its group can still be signaled safely in
    /// between. On Windows the child's process handle keeps its id in any
    /// case.
    ///
    /// \param p    The child process (see \a hpx::process::execute).
    ///
    /// \returns    False if waiting for the child failed (which
    ///             \a hpx::process::wait_for_exit then reports).
    template <typename Process>
    bool wait_until_exited(Process const& p) noexcept;
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/wait_for_exit.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::wait_for_exit;
    HPX_CXX_CORE_EXPORT using windows::wait_for_exit_for;
    HPX_CXX_CORE_EXPORT using windows::wait_until_exited;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/wait_for_exit.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::wait_for_exit;
    HPX_CXX_CORE_EXPORT using posix::wait_for_exit_for;
    HPX_CXX_CORE_EXPORT using posix::wait_until_exited;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
