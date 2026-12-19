//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The handle of a process started by hpx::process::execute was declared in
// hpx/process_local/posix/child.hpp (hpx/process_local/windows/child.hpp on
// Windows) before it was renamed to hpx::process::process_handle. Those
// headers are kept, so that code that includes them still compiles: this test
// includes nothing else of the module (and acknowledges the deprecations, so
// that it builds without a warning).

#define HPX_HAVE_DEPRECATION_WARNINGS_V2_1 0

#include <hpx/config.hpp>
#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/child.hpp>
#else
#include <hpx/process_local/posix/child.hpp>
#endif
#include <hpx/modules/testing.hpp>

// the old header of the platform declares the class of the old name, as it
// did before (the name process_handle is an alias of it, declared by
// hpx/process_local/process_handle.hpp)
int main()
{
#if defined(HPX_WINDOWS)
    hpx::process::windows::child const c;
    HPX_TEST(c.process_handle() == INVALID_HANDLE_VALUE);
#else
    hpx::process::posix::child const c(42);
    HPX_TEST_EQ(c.pid, 42);
#endif
    return hpx::util::report_errors();
}
