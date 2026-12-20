//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper of the launched_locality test: it connects to the test as a new
// locality, which then asks it for its id, and stays connected until the test
// has done so (see launched_locality.hpp).

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>

#include "launched_locality.hpp"

int hpx_main()
{
    // wait until the test has asked this locality for its id
    hpx::distributed::latch done;
    done.connect_to(launched_locality::done_latch);
    done.arrive_and_wait();

    hpx::disconnect();
    return 0;
}

int main(int argc, char* argv[])
{
    // this connects to the running test as a new locality
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;

    return hpx::init(argc, argv, init_args);
}

#endif
