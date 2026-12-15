//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The worker of redirect_force_disconnect: a locality that connects to the
// running application, writes a line to its standard output (redirected to
// the console's) and then waits to be removed with hpx::force_disconnect,
// without reading its standard input (redirected from the console's).

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>

#include <iostream>

// The startup latch is released before the worker has finished starting its
// runtime; the console waits for the running state with this action before
// it disconnects the worker (see redirect_force_disconnect.cpp).
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

int hpx_main()
{
    std::cout << "worker:started" << std::endl;

    // doesn't disconnect itself: the console does (hpx::force_disconnect)
    return 0;
}

int main(int argc, char* argv[])
{
    // connect to the running application
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;

    return hpx::init(argc, argv, init_args);
}

#endif
