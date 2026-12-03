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

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/iostream.hpp>

namespace hpx::process {

    // An end of a pipe (see create_pipe) as a device of the iostream module,
    // for instance for bind_stdout: pipe_source for the end to read from,
    // pipe_sink for the end to write to.
    HPX_CXX_CORE_EXPORT using pipe_end = hpx::iostream::file_descriptor;
    HPX_CXX_CORE_EXPORT using pipe_source =
        hpx::iostream::file_descriptor_source;
    HPX_CXX_CORE_EXPORT using pipe_sink = hpx::iostream::file_descriptor_sink;

    HPX_CXX_CORE_EXPORT inline const char* zero_device()
    {
#if defined(HPX_WINDOWS)
        return "NUL";
#else
        return "/dev/zero";
#endif
    }

    HPX_CXX_CORE_EXPORT inline char const* null_device()
    {
#if defined(HPX_WINDOWS)
        return "NUL";
#else
        return "/dev/null";
#endif
    }
}    // namespace hpx::process
