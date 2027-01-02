// Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/process_local/child.hpp
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/process_local/process_handle.hpp>

#if !defined(DOXYGEN)

// The handle of a process started by hpx::process::execute was called child,
// as the client of the process component (hpx::components::process::child)
// still is. Its name is process_handle now; the old name is deprecated, but
// it stays the name of the class until the end of the deprecation period
// (see posix/child.hpp, windows/child.hpp). It is brought in by a
// using-declaration, as before, so that existing code that declares it with
// `struct` or `class` still compiles.
namespace hpx::process {

#if defined(HPX_WINDOWS)
    HPX_CXX_CORE_EXPORT using windows::child;
#else
    HPX_CXX_CORE_EXPORT using posix::child;
#endif
}    // namespace hpx::process

#endif    // DOXYGEN
