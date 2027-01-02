//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The actions shared by the discovery_auto_join and discovery_lost_locality
// tests and the worker they launch (discovery_worker.cpp), through which the
// tests control the worker localities.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <vector>

// Both sides use this failure detection timeout, as the worker's heartbeat
// depends on it. Short, so that a crashed worker is fenced quickly, but not
// too short: a locality fences a peer whose state didn't change for about two
// of these, and a worker that fences locality 0 ends itself (exit code 69).
// Loaded CI machines stall a whole process for several seconds now and then,
// with 2 s a stall of locality 0 of 4 s was enough to make a worker end
// itself.
inline constexpr std::chrono::milliseconds test_poll_timeout{5000};

// Set by the actions below, polled by the worker's hpx_main.
inline std::atomic<bool> start_requested(false);
inline std::atomic<bool> leave_requested(false);

// Returns whether the worker's supervision runtime is active.
inline bool worker_is_supervised()
{
    return hpx::is_running() && hpx::supervision::is_initialized();
}
HPX_PLAIN_ACTION(worker_is_supervised, worker_is_supervised_action)

// Makes a worker started with --init=later call init().
inline void start_supervision()
{
    start_requested = true;
}
HPX_PLAIN_ACTION(start_supervision, start_supervision_action)

// Makes the worker finalize supervision and disconnect.
inline void leave()
{
    leave_requested = true;
}
HPX_PLAIN_ACTION(leave, leave_action)

// Returns the ids of the localities the worker's supervision runtime joined,
// in ascending order.
inline std::vector<std::uint32_t> worker_peers()
{
    std::vector<std::uint32_t> ids;
    for (auto const& peer : hpx::supervision::testing::local_snapshot_peers())
    {
        ids.push_back(hpx::naming::get_locality_id_from_id(peer.peer_locality));
    }
    std::ranges::sort(ids);
    return ids;
}
HPX_PLAIN_ACTION(worker_peers, worker_peers_action)

// Ends the process with the given exit code without telling anybody, and
// without running any code in it.
inline void end_process(int const exit_code)
{
#if defined(HPX_WINDOWS)
    // std::_Exit ends in ExitProcess on Windows, which still runs the
    // destructors of the static objects of all loaded modules on the calling
    // HPX thread (see crash() in failure_detection_lost_results_actions.hpp).
    // They may suspend it, and nothing would resume it anymore.
    // TerminateProcess ends the process at once, as std::_Exit does on POSIX
    // systems.
    ::TerminateProcess(
        ::GetCurrentProcess(), static_cast<unsigned int>(exit_code));
#else
    std::_Exit(exit_code);
#endif
}

// Ends the process like a real crash would.
inline void crash()
{
    end_process(0);
}
HPX_PLAIN_ACTION(crash, crash_action)
