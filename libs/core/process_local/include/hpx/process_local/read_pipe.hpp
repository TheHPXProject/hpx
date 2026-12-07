//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/process_local/read_pipe.hpp
/// \page hpx::process::read_pipe
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/process_local/pipe.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#endif
#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <optional>
#endif

namespace hpx::process {

    /// The type of a pipe's end (a file descriptor on POSIX systems, a
    /// handle on Windows).
    HPX_CXX_CORE_EXPORT using pipe_handle = decltype(pipe::source);

    /// Reads what a pipe has, waiting at most the given time for something
    /// to come, so that a caller can decide whether to go on waiting (for
    /// instance for a child's output, see \a hpx::process::time_limit).
    ///
    /// \param source   The end of the pipe to read from.
    /// \param buffer   Where to put what was read.
    /// \param size     The size of the buffer.
    /// \param wait     How long to wait at most for something to come (no
    ///                 wait if it is negative, about 24.8 days at most, on
    ///                 Windows the pipe is looked at every 10 ms).
    ///
    /// \returns        The number of bytes read, 0 at the end of the pipe
    ///                 (all of its writers closed it), or no value if
    ///                 nothing came in time.
    ///
    /// \throws hpx::exception (\a hpx::error::invalid_status) if reading
    ///         fails.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT std::optional<std::size_t> read_pipe(
        pipe_handle source, char* buffer, std::size_t size,
        std::chrono::milliseconds wait);
}    // namespace hpx::process
