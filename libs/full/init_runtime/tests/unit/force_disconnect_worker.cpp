//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Helper for the force_disconnect tests. This executable is launched multiple
// times by force_disconnect.cpp (see process::launch_connecting_locality()
// there), each time connecting to the running test as an additional locality.
// Each instance simply keeps the runtime alive and is force-disconnected by
// the console locality or by another worker (via hpx::force_disconnect); it
// never waits on a latch. Only force_disconnect_self_disconnecting.cpp lets
// it initiate its own disconnection as well (see disconnect_slowly()).

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/collectives.hpp>
#include <hpx/modules/runtime_local.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>

// A trivial action used to probe whether a given locality is still reachable,
// i.e. still registered with AGAS and present in the connection caches.
std::uint32_t ping_locality()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(ping_locality, ping_locality_action)

bool worker_is_running()
{
    return hpx::is_running();
}
HPX_PLAIN_ACTION(worker_is_running, worker_is_running_action)

// A long-running action used to simulate a parcel that is still in flight while
// the target locality is being force-disconnected.
std::uint32_t sleep_locality(int const ms)
{
    hpx::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(sleep_locality, sleep_locality_action)

// Ends the process of the locality it runs on, so its result never arrives.
std::uint32_t exit_locality()
{
    std::_Exit(0);
}
HPX_PLAIN_ACTION(exit_locality, exit_locality_action)

// Used to call hpx::force_disconnect from this locality instead of the console.
// Returns the error it reported, or zero if it succeeded.
int force_disconnect_from_here(hpx::id_type const& locality)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    int const result = hpx::force_disconnect(locality, ec);
    if (result != 0 && !ec)
    {
        return -1;
    }
    return ec.value();
}
HPX_PLAIN_ACTION(force_disconnect_from_here, force_disconnect_from_here_action)

// Used to call another locality from this one instead of the console. Returns
// zero if the call returned target's id, -1 if it got no answer within
// timeout_ms, -2 if it returned another id, or the error it failed with.
int ping_from_here(hpx::id_type const& target, int const timeout_ms)
{
    hpx::future<std::uint32_t> f = hpx::async<ping_locality_action>(target);
    if (f.wait_for(std::chrono::milliseconds(timeout_ms)) !=
        hpx::future_status::ready)
    {
        return -1;
    }

    try
    {
        return f.get() == hpx::naming::get_locality_id_from_id(target) ? 0 : -2;
    }
    catch (hpx::exception const& e)
    {
        return static_cast<int>(e.get_error());
    }
}
HPX_PLAIN_ACTION(ping_from_here, ping_from_here_action)

// Counts how often this locality's pre-shutdown and shutdown functions ran,
// see disconnect_slowly(). Checked by main() once hpx::init() returned, i.e.
// after the runtime and all its threads ended: that orders all updates before
// the checks, so relaxed operations are enough throughout.
std::atomic<bool> shutdown_functions_registered{false};
std::atomic<int> pre_shutdown_calls{0};
std::atomic<int> pre_shutdown_finished{0};
std::atomic<int> shutdown_calls{0};

// Whether the shutdown function found the pre-shutdown function finished
// (they must not overlap, and the shutdown function runs last).
std::atomic<bool> shutdown_after_pre_shutdown{true};

// Registers a pre-shutdown function that takes pre_shutdown_ms to finish and
// a shutdown function, then makes this locality disconnect itself, with
// hpx::disconnect() waiting local_wait_ms between checking that the runtime
// still runs and running the shutdown functions. The console removes the
// locality with hpx::force_disconnect() in the meantime, so the shutdown
// functions are run by two paths at once, see
// force_disconnect_self_disconnecting.cpp. Each of them has to run exactly
// once.
void disconnect_slowly(int const local_wait_ms, int const pre_shutdown_ms)
{
    shutdown_functions_registered.store(true, std::memory_order_relaxed);

    hpx::register_pre_shutdown_function([pre_shutdown_ms] {
        pre_shutdown_calls.fetch_add(1, std::memory_order_relaxed);

        // Suspends, the other path reaches the locality meanwhile.
        hpx::this_thread::sleep_for(std::chrono::milliseconds(pre_shutdown_ms));

        pre_shutdown_finished.fetch_add(1, std::memory_order_relaxed);
    });

    hpx::register_shutdown_function([] {
        shutdown_calls.fetch_add(1, std::memory_order_relaxed);
        if (pre_shutdown_finished.load(std::memory_order_relaxed) !=
            pre_shutdown_calls.load(std::memory_order_relaxed))
        {
            shutdown_after_pre_shutdown.store(false, std::memory_order_relaxed);
        }
    });

    // Disconnect on another thread, so this action returns to the console
    // right away. hpx::disconnect() busy-waits for local_wait_ms (in
    // microseconds) on its thread, the locality needs a second worker thread
    // to handle the console's removal meanwhile.
    hpx::post([local_wait_ms] {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::disconnect(-1.0, local_wait_ms * 1000.0, ec);
    });
}
HPX_PLAIN_ACTION(disconnect_slowly, disconnect_slowly_action)

int hpx_main()
{
    // This locality doesn't call hpx::disconnect itself, but will be either
    // disconnected by the console (using hpx::force_disconnect) or forcefully
    // terminated.
    return 0;
}

int main(int argc, char* argv[])
{
    // Note: this uses runtime_mode::connect to instruct this locality to
    // connect to the existing HPX application
    hpx::init_params init_args;
    init_args.mode = hpx::runtime_mode::connect;

    int const result = hpx::init(argc, argv, init_args);

    // Each shutdown function list has to have run exactly once, the shutdown
    // functions after the pre-shutdown functions (see disconnect_slowly()).
    // The exit code reports a violation to the console.
    if (shutdown_functions_registered.load(std::memory_order_relaxed))
    {
        int const pre = pre_shutdown_calls.load(std::memory_order_relaxed);
        int const post = shutdown_calls.load(std::memory_order_relaxed);
        bool const ordered =
            shutdown_after_pre_shutdown.load(std::memory_order_relaxed);
        if (pre != 1 || post != 1 || !ordered)
        {
            std::cerr << "force_disconnect_worker: pre-shutdown functions ran "
                      << pre << " times, shutdown functions " << post
                      << " times" << (ordered ? "" : ", not in order") << "\n";
            return 3;
        }
    }

    return result;
}

#endif
