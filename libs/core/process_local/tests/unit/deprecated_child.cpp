//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The handle of a process started by hpx::process::execute was called
// hpx::process::child before it was renamed to hpx::process::process_handle.
// The old name is a deprecated alias, so that existing code still compiles
// (this test acknowledges the deprecation, so that it builds without a
// warning). Code that included only execute.hpp got the old name from there,
// so this test includes nothing else of the module (see
// deprecated_child_headers.cpp for the old header of the platform).

#define HPX_HAVE_DEPRECATION_WARNINGS_V2_1 0

#include <hpx/config.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/process_local/execute.hpp>

#include <type_traits>

// the old names refer to the renamed types, also the platform's own
static_assert(
    std::is_same_v<hpx::process::child, hpx::process::process_handle>);
#if defined(HPX_WINDOWS)
static_assert(std::is_same_v<hpx::process::windows::child,
    hpx::process::windows::process_handle>);
#else
static_assert(std::is_same_v<hpx::process::posix::child,
    hpx::process::posix::process_handle>);
#endif

int main()
{
    // a handle of the old name is one of the new
    hpx::process::child const old_name;
    hpx::process::process_handle const& new_name = old_name;
#if !defined(HPX_WINDOWS)
    HPX_TEST_EQ(new_name.pid, 0);
#else
    HPX_TEST(new_name.native_handle() == INVALID_HANDLE_VALUE);
#endif
    return hpx::util::report_errors();
}
