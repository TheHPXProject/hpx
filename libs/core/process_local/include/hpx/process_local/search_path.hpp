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

#include <string>

#if defined(DOXYGEN)

namespace hpx::process {

    /// Finds a program in the directories of a search path.
    ///
    /// \param filename The name of the program (on Windows it is also tried
    ///                 with .exe, .com and .bat appended, in this order).
    /// \param path     The directories to search, separated as in the PATH
    ///                 environment variable (default: the value of PATH).
    ///
    /// \returns        The full path of the program, or an empty string if
    ///                 it wasn't found.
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
