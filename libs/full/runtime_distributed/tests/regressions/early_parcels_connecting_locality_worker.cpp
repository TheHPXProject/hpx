//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The worker of the early_parcels_connecting_locality test: it connects to the
// running test as a new locality, receives its actions, and disconnects once
// the test asks it to.

#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>

#include <chrono>

#include "early_parcels_connecting_locality.hpp"

int hpx_main()
{
    while (!disconnect_requested.load(std::memory_order_relaxed))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    hpx::disconnect();
    return 0;
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;

    return hpx::init(argc, argv, init_args);
}
