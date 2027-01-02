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

/// \file hpx/process_local/execute.hpp
/// \page hpx::process::execute
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// Starts a child process on this machine.
    ///
    /// What is started and how is given by the initializers (see
    /// \a hpx::process::run_exe and the other initializers of
    /// hpx/process_local/initializers.hpp): the program (\a run_exe or
    /// \a set_cmd_line), its arguments (\a set_args), its environment
    /// (\a set_env, \a inherit_env), its working directory
    /// (\a start_in_dir), its standard streams (\a close_stdin and the
    /// others), and what happens if it can't be started
    /// (\a throw_on_error). Each initializer is called at the stages of the
    /// start it is interested in (before, on success or on failure of
    /// fork/exec on POSIX systems, of CreateProcess on Windows).
    ///
    /// \tparam Initializers  The types of the initializers (deduced).
    ///
    /// \param initializers   The initializers that describe the child
    ///                       process.
    ///
    /// \returns  The handle of the child process (see
    ///           \a hpx::process::process_handle). Without
    ///           \a throw_on_error, a child that couldn't be started is
    ///           only reported by the initializers given for that case.
    template <typename... Initializers>
    process_handle execute(Initializers&&... initializers);
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/execute.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::execute;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/execute.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::execute;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
