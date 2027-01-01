//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An exception from hpx_main while a normal shutdown is in progress already
// must end the application on a single locality as well (see
// hpx_main_exception_during_shutdown for several localities)
//
// hpx_main starts a thread that waits for something that never comes, asks
// for a normal shutdown (hpx::finalize()), and throws a while later. The
// normal shutdown waits for all threads to end, which the waiting thread
// never does. The exception has to switch it to the shutdown after an error,
// which aborts that wait. This test is expected to fail: the application has
// to end with an error. If the exception is ignored because a shutdown is
// running already, the test runs until ctest's timeout ends it.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/latch.hpp>

#include <chrono>
#include <stdexcept>

// Never counted down: a thread waiting for it stays suspended until it's
// aborted. At namespace scope, so that it outlives that thread (a waiter
// that is still there when hpx_main has ended must find it).
hpx::latch never_released(1);

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    // The thread that never ends on its own. Aborting it makes the wait
    // throw, which is stored in the (dropped) future.
    hpx::future<void> waiting = hpx::async([] { never_released.wait(); });

    // Starts the normal shutdown, which waits for all threads to end.
    hpx::finalize();

    // Give the shutdown the time to start waiting, then fail.
    hpx::this_thread::sleep_for(std::chrono::seconds(1));
    throw std::runtime_error("this exception from hpx_main is expected");
}

int main(int argc, char* argv[])
{
    return hpx::init(argc, argv);
}
#endif
