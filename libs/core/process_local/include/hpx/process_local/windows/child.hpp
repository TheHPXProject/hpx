//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This header declared the handle of a process started by execute, which is
// hpx::process::windows::process_handle now (see process_handle.hpp). It is kept so
// that code that includes it still compiles: it supplies the deprecated alias
// hpx::process::windows::child (and hpx::process::child).

#pragma once

#include <hpx/config.hpp>
#include <hpx/process_local/child.hpp>
