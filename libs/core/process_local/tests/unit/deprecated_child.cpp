//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The handle of a process started by hpx::process::execute was called
// hpx::process::child before it was renamed to hpx::process::process_handle.
// The old name is deprecated, but it stays the name of the class until the end
// of the deprecation period, so that existing code still compiles, also code
// that declares it with `struct` or `class` (this test acknowledges the
// deprecation of the Windows member function process_handle(), so that it
// builds without a warning). Code that included only execute.hpp got the old
// name from there,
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

// The old names are those of classes: they can be named in an elaborated type
// specifier, which an alias can't.
#if defined(HPX_WINDOWS)
[[maybe_unused]] class hpx::process::windows::child* platform_child = nullptr;
[[maybe_unused]] class hpx::process::child* old_child = nullptr;
#else
[[maybe_unused]] struct hpx::process::posix::child* platform_child = nullptr;
[[maybe_unused]] struct hpx::process::child* old_child = nullptr;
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

    // the old name of native_handle()
    HPX_TEST(old_name.process_handle() == new_name.native_handle());
#endif
    return hpx::util::report_errors();
}
