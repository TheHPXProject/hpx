// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

namespace hpx::process::posix {
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::string search_path(
        std::string const& filename, std::string path = "");

    // The paths execvp(3) tries for a program, in their order: the name
    // itself if it has a slash; otherwise the name in each entry of the
    // search path (PATH if path is empty, the system's default search path
    // if PATH isn't set), ./name for an empty entry. None for an empty name.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::vector<std::string>
    search_path_candidates(std::string const& filename, std::string path = "");
}    // namespace hpx::process::posix

#endif
