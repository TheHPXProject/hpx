// Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/child.hpp>

namespace hpx::process::windows {

    // The handle of a process started by execute: its PROCESS_INFORMATION,
    // whose handles it closes, and which native_handle() returns. (The class
    // is still called child during the deprecation of that name, see
    // child.hpp.)
    HPX_CXX_CORE_EXPORT using process_handle = child;
}    // namespace hpx::process::windows

#endif
