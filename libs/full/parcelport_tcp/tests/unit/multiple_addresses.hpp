//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The actions of the multiple_addresses test, both the test and the locality
// it launches have them.

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>

#include <cstdint>
#include <numeric>
#include <vector>

// the id of the locality this runs on
inline std::uint32_t multiple_addresses_locality_id()
{
    return hpx::get_locality_id();
}
HPX_PLAIN_ACTION(
    multiple_addresses_locality_id, multiple_addresses_locality_id_action)

// Ask the given locality for its id from here: the locality this runs on
// connects to the other one (with the address list that locality advertises)
inline std::uint32_t multiple_addresses_call_back(hpx::id_type const& origin)
{
    return hpx::async<multiple_addresses_locality_id_action>(origin).get();
}
HPX_PLAIN_ACTION(
    multiple_addresses_call_back, multiple_addresses_call_back_action)

// the sum of the given values, to send a larger message
inline double multiple_addresses_sum(std::vector<double> const& values)
{
    return std::accumulate(values.begin(), values.end(), 0.0);
}
HPX_PLAIN_ACTION(multiple_addresses_sum, multiple_addresses_sum_action)

// the name of the latch the launched locality waits on until the test is done
inline constexpr char const* multiple_addresses_done =
    "multiple_addresses_done";
#endif
