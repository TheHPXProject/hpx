//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The handle of a process started by hpx::process::execute was declared in
// hpx/process_local/posix/child.hpp (hpx/process_local/windows/child.hpp on
// Windows) before it was renamed to hpx::process::process_handle. Those
// headers are kept, so that code that includes them still compiles: this test
// includes nothing else of the module (and acknowledges the deprecation, so
// that it builds without a warning).

#define HPX_HAVE_DEPRECATION_WARNINGS_V2_1 0

#include <hpx/config.hpp>
#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/child.hpp>
#else
#include <hpx/process_local/posix/child.hpp>
#endif
#include <hpx/modules/testing.hpp>

#include <type_traits>

// the old names of the platform's header refer to the renamed types
#if defined(HPX_WINDOWS)
static_assert(std::is_same_v<hpx::process::windows::child,
    hpx::process::windows::process_handle>);
#else
static_assert(std::is_same_v<hpx::process::posix::child,
    hpx::process::posix::process_handle>);
#endif
static_assert(
    std::is_same_v<hpx::process::child, hpx::process::process_handle>);

int main()
{
    return hpx::util::report_errors();
}
