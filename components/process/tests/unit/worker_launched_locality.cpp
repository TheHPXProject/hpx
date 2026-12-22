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

#include <chrono>
#include <string_view>
#include <thread>
#include <vector>

namespace {

    // --exit-after-connecting: disconnect as soon as the locality has
    // connected (and sent its id), without waiting for the test
    bool exit_after_connecting = false;
}    // namespace

int hpx_main()
{
    if (exit_after_connecting)
    {
        hpx::disconnect();
        return 0;
    }

    // wait until the test has asked this locality for its id
    hpx::distributed::latch done;
    done.connect_to(launched_locality::done_latch);
    done.arrive_and_wait();

    hpx::disconnect();
    return 0;
}

int main(int argc, char* argv[])
{
    // The test also launches this program as a child process that never
    // becomes a locality: one that exits right away, and one that runs until
    // it is ended (see launched_locality.cpp). And as a locality that exits as
    // soon as it has connected, an option HPX doesn't get to see.
    std::vector<char*> args;
    for (int i = 0; i != argc; ++i)
    {
        std::string_view const arg = argv[i];
        if (arg == "--exit-after-connecting")
        {
            exit_after_connecting = true;
            continue;
        }
        args.push_back(argv[i]);
        if (arg == "--exit-before-connecting")
        {
            return 3;
        }
        if (arg == "--never-connect")
        {
            for (;;)
            {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        }
    }

    // this connects to the running test as a new locality
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;

    args.push_back(nullptr);
    return hpx::init(static_cast<int>(args.size() - 1), args.data(), init_args);
}

#endif
