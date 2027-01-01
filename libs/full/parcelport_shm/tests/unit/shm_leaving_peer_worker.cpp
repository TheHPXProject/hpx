//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The worker of the test shm_leaving_peer: a locality that connects to the
// running test, calls it once, checks the messages it gets, and leaves
// (hpx::disconnect) once the test asks it to. Its exit code reports its
// checks.

#include <hpx/config.hpp>

#if defined(HPX_HAVE_PARCELPORT_SHM)
#include "shm_leaving_peer.hpp"

#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <iostream>
#include <string>

namespace {

    // a test that hasn't asked this one to leave by then has hung
    constexpr auto leave_timeout = std::chrono::seconds(240);
}    // namespace

int hpx_main()
{
    // the shared-memory parcelport runs here, with the key of the test
    std::string const mine = leaving_peer_shm();
    HPX_TEST_EQ(
        hpx::get_config_entry("hpx.parcel.shm.enable", "1"), std::string("1"));
    HPX_TEST_EQ(
        hpx::async<leaving_peer_shm_action>(hpx::find_root_locality()).get(),
        mine);

    auto const deadline = std::chrono::steady_clock::now() + leave_timeout;
    while (!leaving_peer_leave_requested.load(std::memory_order_relaxed) &&
        std::chrono::steady_clock::now() < deadline)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    HPX_TEST(leaving_peer_leave_requested.load(std::memory_order_relaxed));

    hpx::disconnect();
    return 0;
}

int main(int argc, char* argv[])
{
    hpx::init_params params;

    // hpx_main runs on this locality as well, though it isn't the console
    params.cfg.emplace_back("hpx.run_hpx_main!=1");

    // connect to the running test
    params.mode = hpx::runtime_mode::connect;

    int const result = hpx::init(argc, argv, params);
    hpx::util::format_to(std::cout,
        "worker: {} messages received, {} of them wrong\n",
        leaving_peer_received.load(std::memory_order_relaxed),
        leaving_peer_wrong.load(std::memory_order_relaxed))
        << std::flush;
    return result != 0 ? result : hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
