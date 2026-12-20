//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The actions shared by the early_parcels_connecting_locality test and the
// worker it launches: both executables have to know them, the worker to run
// them and the test to send them.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/actions.hpp>

#include <atomic>
#include <cstddef>

// the number of ping actions this locality has run (a counter that publishes
// nothing, all accesses are relaxed)
inline std::atomic<std::size_t> pings_received(0);

// shows that a locality runs actions
inline void ping()
{
    pings_received.fetch_add(1, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(ping, ping_action)

// set on a worker once the test asks it to disconnect (publishes nothing, all
// accesses are relaxed)
inline std::atomic<bool> disconnect_requested(false);

inline void request_disconnect()
{
    disconnect_requested.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(request_disconnect, request_disconnect_action)

inline std::size_t get_pings_received()
{
    return pings_received.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(get_pings_received, get_pings_received_action)
