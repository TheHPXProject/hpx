//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// thread_pool_base measures over 100 us how many nanoseconds a step of the
// timestamp takes. The timestamp has to advance in that time: if it doesn't,
// times given in nanoseconds (the yield delay of the fork_join_executor, for
// instance) are taken for numbers of steps.

#include <hpx/modules/hardware.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdint>

int main()
{
    using clock = std::chrono::steady_clock;

    for (int i = 0; i != 100; ++i)
    {
        std::uint64_t const first = hpx::util::hardware::timestamp();
        auto const start = clock::now();
        while (clock::now() - start < std::chrono::microseconds(100))
        {
        }
        HPX_TEST_LT(first, hpx::util::hardware::timestamp());
    }

    return hpx::util::report_errors();
}
