//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The locality the multiple_addresses test launches. It connects to the test
// with the address list it gets from launch_connecting_locality (that of the
// test, in HPX_AGAS_SERVER_ADDRESS), advertises the same list itself, and
// waits until the test is done with it.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/lcos.hpp>

#include "multiple_addresses.hpp"

#include <string>
#include <vector>

int hpx_main()
{
    // wait until the test is done with this locality
    hpx::distributed::latch done;
    done.connect_to(multiple_addresses_done);
    done.arrive_and_wait();

    hpx::disconnect();
    return 0;
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {
        // run hpx_main above although this is not the console locality
        "hpx.run_hpx_main!=1",

        // make sure networking is not disabled
        "hpx.expect_connecting_localities!=1"};

    // connect to the running test
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;
    init_args.cfg = cfg;

    return hpx::init(argc, argv, init_args);
}
#endif
