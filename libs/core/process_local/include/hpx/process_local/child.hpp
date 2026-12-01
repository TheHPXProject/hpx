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

/// \file hpx/process_local/child.hpp
/// \page hpx::process::child
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// A child process started by \a hpx::process::execute. It identifies
    /// the process for \a hpx::process::wait_for_exit and
    /// \a hpx::process::terminate. On POSIX systems it holds the process id
    /// (\a pid), on Windows the PROCESS_INFORMATION of the process (whose
    /// handles it closes when it is destroyed; it can be moved, not copied).
    class child;
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/child.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::child;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/child.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::child;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
