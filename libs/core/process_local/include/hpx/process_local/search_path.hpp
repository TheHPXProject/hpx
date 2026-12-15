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

/// \file hpx/process_local/search_path.hpp
/// \page hpx::process::search_path
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif

#if defined(DOXYGEN)

namespace hpx::process {

    /// Finds a program in the directories of a search path.
    ///
    /// On POSIX systems the program is looked for as execvp(3) does: a name
    /// with a slash is returned as it is; otherwise the entries of the
    /// search path are tried in their order, an empty entry being the
    /// working directory (returned as ./filename), and the first executable
    /// regular file is taken. Without \a path the PATH environment variable
    /// is used, or the system's default search path if PATH is not set (an
    /// empty PATH is one empty entry).
    ///
    /// \param filename The name of the program (on Windows it is also tried
    ///                 with .exe, .com and .bat appended, in this order).
    /// \param path     The directories to search, separated as in the PATH
    ///                 environment variable (default: the value of PATH).
    ///
    /// \returns        The path of the program, or an empty string if it
    ///                 wasn't found.
    HPX_CORE_EXPORT std::string search_path(
        std::string const& filename, std::string path = "");
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/search_path.hpp>
namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::search_path;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/search_path.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::search_path;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
