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

/// \file hpx/process_local/pipe.hpp
/// \page hpx::process::pipe, hpx::process::make_pipe
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// The two ends of a pipe: \a source to read from, \a sink to write to
    /// (file descriptors on POSIX systems, handles on Windows). See
    /// \a hpx::process::create_pipe.
    struct pipe;

    /// Makes a \a pipe of the given ends.
    ///
    /// \param source   The end to read from.
    /// \param sink     The end to write to.
    ///
    /// \returns        The pipe.
    template <typename Handle>
    pipe make_pipe(Handle source, Handle sink);
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/pipe.hpp>
namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::make_pipe;
    HPX_CXX_CORE_EXPORT using windows::pipe;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/pipe.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::make_pipe;
    HPX_CXX_CORE_EXPORT using posix::pipe;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
