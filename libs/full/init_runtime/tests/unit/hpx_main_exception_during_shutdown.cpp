//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An exception from hpx_main while a normal shutdown is in progress already
// must end the application (follow-up of #8967)
//
// hpx_main runs on all three localities:
//  - locality 1 asks for a normal shutdown (hpx::finalize()) right away and
//    returns an error code,
//  - locality 2 waits in the global barrier, which can't complete anymore,
//  - the root locality (0) throws from hpx_main a while later, once the
//    normal shutdown locality 1 asked for is in progress.
// The normal shutdown waits for the application's work to end (termination
// detection), which never happens while locality 2 waits in the barrier. The
// exception has to switch it to the shutdown after an error, which aborts
// that wait. All localities then end with an error: this test is expected to
// fail, and hpxrun.py reports success only if every process returns an error.
// If the exception is ignored because a shutdown is running already, the test
// runs until ctest's timeout ends it.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    switch (hpx::get_locality_id())
    {
    case 0:
        // Give locality 1 the time to start the normal shutdown (its request
        // reaches this locality within milliseconds), then fail.
        hpx::this_thread::sleep_for(std::chrono::seconds(2));
        throw std::runtime_error("this exception from hpx_main is expected");

    case 1:
        // Starts the normal shutdown. The error code makes this locality's
        // process fail as well, as the test expects of all of them.
        hpx::finalize();
        return 1;

    default:
        break;
    }

    // Can't complete: neither locality 0 nor locality 1 enters the barrier.
    // Ending the application must abort this wait, which then throws.
    hpx::distributed::barrier::synchronize();

    // The barrier must not complete without all localities: report that as
    // unexpected, the expected result is an error
    std::cerr << "unexpected: the barrier completed on locality "
              << hpx::get_locality_id() << "\n";
    hpx::finalize();
    return 0;
}

int main(int argc, char* argv[])
{
    // run hpx_main on all localities
    std::vector<std::string> const cfg = {"hpx.run_hpx_main!=1"};

    hpx::init_params init_args;
    init_args.cfg = cfg;

    return hpx::init(argc, argv, init_args);
}
#endif
