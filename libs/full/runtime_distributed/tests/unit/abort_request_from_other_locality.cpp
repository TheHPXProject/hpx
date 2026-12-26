//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The abort_suspended_threads action of runtime_support aborts the suspended
// threads of a locality. Only the root locality asks for it, from the
// shutdown after hpx_main has thrown, which shuts that locality down next.
// A request of any other locality has to be ignored: the locality would go
// on running with its suspended work cancelled.
//
// Here locality 1 asks the root locality to abort its threads while two
// threads are suspended there: hpx_main, waiting for locality 1, and another
// one that sleeps. Both have to end normally.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/runtime_distributed/server/runtime_support.hpp>

#include <chrono>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// Runs on locality 1: asks the root locality to abort its suspended threads,
// which only the root locality may do.
void request_abort_on_root()
{
    using action_type = hpx::components::server::runtime_support::
        abort_suspended_threads_action;

    hpx::async<action_type>(
        hpx::find_root_locality(), 1.0, hpx::get_locality_id())
        .get();
}
HPX_PLAIN_ACTION(request_abort_on_root)

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST(!remotes.empty());
    if (remotes.empty())
    {
        return hpx::finalize();
    }

    // Suspended while the request is handled: it must not be aborted (which
    // would make the sleep throw).
    hpx::future<bool> sleeper = hpx::async([] {
        try
        {
            hpx::this_thread::sleep_for(std::chrono::seconds(2));
            return true;
        }
        catch (...)
        {
            return false;
        }
    });

    // This thread is suspended as well while it waits, and must not be
    // aborted either.
    hpx::async<request_abort_on_root_action>(remotes[0]).get();

    HPX_TEST(sleeper.get());

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
