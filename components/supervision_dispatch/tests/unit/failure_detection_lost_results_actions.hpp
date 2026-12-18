//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The actions shared by the failure_detection_lost_results test and the worker
// it launches.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdlib>

// Both sides use this timeout, as the worker's heartbeat depends on it.
inline constexpr std::chrono::milliseconds test_poll_timeout{2000};

inline std::atomic<std::size_t> calls_started(0);

// Returns whether the worker can be joined.
inline bool worker_is_supervised()
{
    return hpx::is_running() && hpx::supervision::is_initialized();
}
HPX_PLAIN_ACTION(worker_is_supervised, worker_is_supervised_action)

// Never returns, so the caller waits for a result that never arrives.
inline int wait_forever()
{
    ++calls_started;
    while (true)
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}
HPX_PLAIN_ACTION(wait_forever, wait_forever_action)
HPX_REGISTER_FENCED_ACTION_DECLARATION(wait_forever_action)
HPX_REGISTER_FENCED_ACTION(wait_forever_action)

inline std::size_t get_calls_started()
{
    return calls_started.load();
}
HPX_PLAIN_ACTION(get_calls_started, get_calls_started_action)

// Ends the process without telling anybody.
inline void crash()
{
    std::_Exit(0);
}
HPX_PLAIN_ACTION(crash, crash_action)
