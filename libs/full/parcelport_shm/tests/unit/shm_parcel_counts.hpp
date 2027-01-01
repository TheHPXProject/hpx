//  Copyright (c) 2027 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The parcels a locality has sent over shm, for the tests: with the
// parcelport counters built in, a test sees that its parcels didn't go over
// TCP. Without them the count is always 0, and every count is reached.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_PARCELPORT_SHM)
#include <hpx/hpx.hpp>
#include <hpx/modules/parcelset.hpp>

#include <chrono>
#include <cstdint>

inline std::int64_t shm_parcels_sent()
{
#if defined(HPX_HAVE_PARCELPORT_COUNTERS)
    return hpx::parcelset::get_parcel_handler().get_parcel_send_count(
        "shm", false);
#else
    return 0;
#endif
}

// A send is counted once it has been published: its answer may arrive
// first. Waits up to 10 s for the count.
inline bool shm_parcels_sent_reach(std::int64_t const count)
{
    auto const until =
        std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (shm_parcels_sent() < count)
    {
        if (std::chrono::steady_clock::now() > until)
        {
            return false;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}
#endif
