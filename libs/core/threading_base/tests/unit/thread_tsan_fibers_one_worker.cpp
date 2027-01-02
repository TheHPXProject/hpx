//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Checks the ThreadSanitizer fiber annotations of the coroutine context
// switches with a running HPX runtime and one worker thread, see
// thread_tsan_fibers_checks.hpp. This test has to run clean under
// ThreadSanitizer; it is the counterpart of the coroutine only test
// coroutine_tsan_fibers.

#include "thread_tsan_fibers_checks.hpp"

#include <hpx/init.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>

namespace {

    // every HPX thread of this test runs on the same worker thread, they only
    // take turns, so this is the case ThreadSanitizer cannot see without the
    // fiber annotations
    void test()
    {
        HPX_TEST_EQ(hpx::get_num_worker_threads(), 1u);
        tsan_fiber_checks::test_one_fiber_per_hpx_thread();
    }
}    // namespace

int hpx_main()
{
    test();

    tsan_fiber_checks::test_fiber_kept_across_suspension();
    tsan_fiber_checks::test_recycled_threads();

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    hpx::local::init(hpx_main, argc, argv);
    return hpx::util::report_errors();
}
