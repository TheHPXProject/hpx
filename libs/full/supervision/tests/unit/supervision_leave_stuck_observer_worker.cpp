//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper for the supervision_leave_stuck_observer test. Launched twice by that
// test (see process::launch_connecting_locality() there), each time connecting
// to the running test as an additional locality. One instance registers an
// observer whose callback never returns, the other one tracks the observed
// target and leaves (hpx::disconnect) when asked to. Both leave when asked to.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/supervision.hpp>

#include <atomic>
#include <chrono>
#include <string>
#include <vector>

namespace {

    // Flags that publish no other data: relaxed accesses suffice.
    std::atomic<bool> leave_requested{false};
    std::atomic<bool> callback_entered{false};
    std::atomic<bool> callback_released{false};
}    // namespace

// The launch latch is released before the worker finishes runtime startup,
// the test uses this to wait for the running state.
bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// Registers an observer living on this locality for target with the
// supervision manager on manager_locality. Its callback does not return before
// release_stuck_callback() was called: to the manager it looks like a callback
// on a locality that died without its connection reporting an error. Returns
// the observer handle.
hpx::id_type register_stuck_observer(
    hpx::id_type const& manager_locality, hpx::id_type const& target)
{
    return hpx::supervision::register_observer(hpx::launch::sync,
        manager_locality, target,
        [](hpx::supervision::lifecycle_event_notification const&) {
            callback_entered.store(true, std::memory_order_relaxed);
            while (!callback_released.load(std::memory_order_relaxed))
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return true;
        });
}
HPX_PLAIN_ACTION(register_stuck_observer, register_stuck_observer_action)

bool stuck_callback_entered()
{
    return callback_entered.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(stuck_callback_entered, stuck_callback_entered_action)

void release_stuck_callback()
{
    callback_released.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(release_stuck_callback, release_stuck_callback_action)

// Makes hpx_main below disconnect this locality.
void leave()
{
    leave_requested.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(leave, leave_action)

int hpx_main()
{
    while (!leave_requested.load(std::memory_order_relaxed))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    // without a time limit: the test checks that leaving does not wait for
    // anything that never finishes
    hpx::disconnect();
    return 0;
}

int main(int argc, char* argv[])
{
    std::vector<std::string> const cfg = {
        // Make sure hpx_main above will be executed even if this is not the
        // console locality.
        "hpx.run_hpx_main!=1",

        // Make sure networking will not be disabled.
        "hpx.expect_connecting_localities!=1"};

    // Note: this uses runtime_mode::connect to instruct this locality to
    // connect to the existing HPX application
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;
    init_args.cfg = cfg;

    return hpx::init(argc, argv, init_args);
}

#endif
