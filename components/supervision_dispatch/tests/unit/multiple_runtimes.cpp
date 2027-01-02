//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The state of the supervision dispatcher lives as long as the process, the
// registry and the background loops it tracks belong to one runtime. Several
// runtimes may run one after the other in the same process (see the
// regression test multiple_init_distributed). Each of them has to get a fresh
// dispatcher from hpx::supervision::init(), with running background loops,
// whether or not the application called hpx::supervision::finalize() before
// the previous runtime shut down.
//
// Runs on two localities, hpx_main runs on both of them.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_NETWORKING)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <chrono>
#include <cstdint>

namespace {

    // The heartbeat loop publishes every fourth of this, keeps the test fast.
    constexpr std::chrono::milliseconds test_poll_timeout{400};

    // Long enough for both localities to find each other.
    constexpr std::chrono::seconds test_discovery_timeout{2};

    // generous, for Debug builds on loaded CI machines
    constexpr std::chrono::seconds test_deadline{60};

    // Which runtime of this process is running, counted from 0.
    int current_runtime = 0;

    // Whether the background loops of this locality's dispatcher run: the
    // heartbeat loop publishes event::running again and again, each
    // publication increments the event sequence number.
    bool heartbeat_progresses(hpx::supervision::registry const& handle)
    {
        hpx::supervision::lifecycle_state const first =
            hpx::supervision::query_state(handle).get();

        auto const deadline = std::chrono::steady_clock::now() + test_deadline;
        while (std::chrono::steady_clock::now() < deadline)
        {
            hpx::supervision::lifecycle_state const current =
                hpx::supervision::query_state(handle).get();

            // Two more publications: at least one of them happened after the
            // first query, by a loop that is still running.
            if (current.last_event == hpx::supervision::event::running &&
                current.event_sequence_number >=
                    first.event_sequence_number + 2)
            {
                return true;
            }
            hpx::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return false;
    }
}    // namespace

int hpx_main()
{
    // The previous runtime ended, so did its dispatcher. Without resetting the
    // dispatcher state at runtime shutdown, this would still report the
    // dispatcher of the previous runtime as active, and init() would return
    // its registry.
    HPX_TEST(!hpx::supervision::is_initialized());

    hpx::supervision::testing::set_failure_detection_poll_timeout_for_testing(
        test_poll_timeout);

    hpx::supervision::registry const handle =
        hpx::supervision::init(hpx::launch::sync, test_discovery_timeout);
    HPX_TEST(handle);
    HPX_TEST(hpx::supervision::is_initialized());

    // A dispatcher left over from the previous runtime would have no running
    // loops.
    HPX_TEST(heartbeat_progresses(handle));

    // Both localities have checked their heartbeat before either of them
    // starts to end the application. hpx::finalize() on either locality
    // makes locality 0 start shutting down, which ends its background loops
    // (see runtime_support::shutdown_all()): a locality that got here first
    // would otherwise stop the heartbeat of the other one while that is
    // still checking it.
    hpx::distributed::barrier::synchronize();

    // The second runtime finalizes supervision explicitly, the others leave
    // that to the runtime shutting down. Both have to leave the dispatcher
    // ready for the next runtime.
    if (current_runtime == 1)
    {
        hpx::supervision::finalize();
        HPX_TEST(!hpx::supervision::is_initialized());
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    for (current_runtime = 0; current_runtime != 3; ++current_runtime)
    {
        HPX_TEST_EQ(hpx::init(argc, argv), 0);

        // The runtime is gone, so has to be its dispatcher.
        HPX_TEST(!hpx::supervision::is_initialized());
    }
    return hpx::util::report_errors();
}
#else
int main()
{
    return 0;
}
#endif
