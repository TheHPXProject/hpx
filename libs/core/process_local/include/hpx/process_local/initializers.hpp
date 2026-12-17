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

/// \file hpx/process_local/initializers.hpp
/// \page hpx::process::run_exe, hpx::process::set_args, hpx::process::set_env
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/process_local/remote_launcher.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif

#if defined(DOXYGEN)

namespace hpx::process {

    /// Sets the program a child process runs (see
    /// \a hpx::process::execute).
    ///
    /// \param path The path of the program (a string or a
    ///             \a hpx::filesystem::path).
    ///
    /// \returns    The initializer.
    template <typename Path>
    unspecified run_exe(Path const& path);

    /// Sets the program a child process runs, found as the system finds a
    /// program it is given by name (see \a hpx::process::execute). On
    /// POSIX systems as execvp(3) does: the child tries the name in each
    /// entry of the PATH in their order (see \a hpx::process::search_path),
    /// going on after one that isn't there or can't be run, so that a
    /// relative entry is relative to the child's working directory. On
    /// Windows by CreateProcess's own search, from the first word of the
    /// command line (set by \a hpx::process::set_args or
    /// \a hpx::process::set_cmd_line, or the name alone). A name with a
    /// directory is that file (on Windows with .exe appended if it has no
    /// extension). A program that isn't found isn't started: the launch
    /// fails (see \a hpx::process::throw_on_error).
    ///
    /// \param name The name of the program.
    ///
    /// \returns    The initializer.
    unspecified run_exe_from_path(std::string name);

    /// Sets the command line arguments of a child process (see
    /// \a hpx::process::execute), the first of which is the program's name
    /// as the program sees it.
    ///
    /// \param args A range of strings, the arguments.
    ///
    /// \returns    The initializer.
    template <typename Range>
    unspecified set_args(Range const& args);

    /// Sets the program and the arguments of a child process from one
    /// command line, split at blanks (see \a hpx::process::execute).
    class set_cmd_line
    {
    public:
        /// \param cmd_line The command line.
        explicit set_cmd_line(std::string const& cmd_line);
    };

    /// Sets the environment of a child process (see
    /// \a hpx::process::execute).
    ///
    /// \param env  A range of strings of the form name=value.
    ///
    /// \returns    The initializer.
    template <typename Range>
    unspecified set_env(Range const& env);

    /// Gives a child process the environment of this process (see
    /// \a hpx::process::execute).
    class inherit_env;

    /// Sets the working directory of a child process (see
    /// \a hpx::process::execute).
    class start_in_dir
    {
    public:
        /// \param dir  The working directory.
        explicit start_in_dir(std::string const& dir);
    };

    /// Runs the program on another host, by starting a launcher on this one
    /// (see \a hpx::process::execute). The child process is the launcher: its
    /// standard streams are the ones of the program, and its exit code is the
    /// one of the program. Ending it doesn't always end the program, this
    /// depends on the launcher.
    ///
    /// The other initializers describe the program on the other host, which
    /// needs a POSIX shell. \a start_in_dir is its directory there. The
    /// variables of \a set_env are added to its environment there (other users
    /// of both hosts may read them, they are part of the command lines), the
    /// ones of \a inherit_env aren't sent (but \a hpx::process::srun does so
    /// itself). The first argument, its name, is the path of the program. It
    /// reads its standard input only if that was given by an initializer.
    ///
    /// \param host     The name of the host.
    /// \param launcher What runs the program there: \a hpx::process::ssh (the
    ///                 default), \a hpx::process::srun, or
    ///                 \a hpx::process::launcher_command.
    ///
    /// \returns        The initializer.
    unspecified on_host(std::string host, remote_launcher launcher = ssh());

    /// Throws an hpx::exception from \a hpx::process::execute if the child
    /// process couldn't be started (on POSIX systems also if its program
    /// couldn't be run).
    class throw_on_error;
}    // namespace hpx::process

#else

// The initializers of the platform, in hpx::process::initializers (which a
// user of hpx::components::process brings into that namespace) and in
// hpx::process itself.
#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/initializers.hpp>

namespace hpx::process::initializers {

    HPX_CXX_CORE_EXPORT using namespace windows::initializers;
}    // namespace hpx::process::initializers

#else
#include <hpx/process_local/posix/initializers.hpp>

namespace hpx::process::initializers {

    HPX_CXX_CORE_EXPORT using namespace posix::initializers;
}    // namespace hpx::process::initializers

#endif

// (the launchers of on_host are used together with the initializers)
namespace hpx::process::initializers {

    HPX_CXX_CORE_EXPORT using hpx::process::launcher_command;
    HPX_CXX_CORE_EXPORT using hpx::process::remote_launcher;
    HPX_CXX_CORE_EXPORT using hpx::process::srun;
    HPX_CXX_CORE_EXPORT using hpx::process::ssh;
}    // namespace hpx::process::initializers

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using namespace initializers;
}    // namespace hpx::process

#endif    // DOXYGEN
