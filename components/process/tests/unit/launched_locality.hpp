//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// What the launched_locality test and the locality it launches
// (worker_launched_locality) share: an action that tells which locality it
// runs on, and the name of the latch the launched localities wait on before
// they disconnect.

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>

namespace launched_locality {

    // the id of the locality this runs on, as it knows itself
    inline hpx::id_type here()
    {
        return hpx::find_here();
    }

    // The launched localities stay connected until the test is done with
    // them: they arrive at this latch, which the test registers, and wait
    // for the test to arrive as well.
    inline constexpr char const* done_latch = "launched_locality/done";
}    // namespace launched_locality

HPX_PLAIN_ACTION(launched_locality::here, launched_locality_here_action)

#endif
