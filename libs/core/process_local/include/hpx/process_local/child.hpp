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
// still is. The old names are kept for existing code, which gets a warning.
namespace hpx::process {

#if defined(HPX_WINDOWS)
    namespace windows {

        HPX_CXX_CORE_EXPORT using child HPX_DEPRECATED_V(2, 1,
            "hpx::process::windows::child is deprecated, use "
            "hpx::process::windows::process_handle instead") = process_handle;
    }    // namespace windows
#else
    namespace posix {

        HPX_CXX_CORE_EXPORT using child HPX_DEPRECATED_V(2, 1,
            "hpx::process::posix::child is deprecated, use "
            "hpx::process::posix::process_handle instead") = process_handle;
    }    // namespace posix
#endif

    HPX_CXX_CORE_EXPORT using child HPX_DEPRECATED_V(2, 1,
        "hpx::process::child is deprecated, use hpx::process::process_handle "
        "instead") = process_handle;
}    // namespace hpx::process

#endif    // DOXYGEN
