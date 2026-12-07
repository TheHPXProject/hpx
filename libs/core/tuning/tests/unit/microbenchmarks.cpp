//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Smoke tests: the measurements run and return plausible values. Their size
// depends on the machine, so only signs and orders are checked.

#include <hpx/config.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/topology.hpp>
#include <hpx/modules/tuning.hpp>

#include <hpx/hpx_main.hpp>

#include <cstddef>
#include <vector>

namespace tuning = hpx::tuning;

int main()
{
    tuning::microbenchmark_options const options{5};

    tuning::summary const clock = tuning::measure_clock_read(options);
    HPX_TEST_EQ(clock.count, std::size_t(5));
    HPX_TEST_LT(0.0, clock.median);
    HPX_TEST_LTE(clock.min, clock.median);
    HPX_TEST_LTE(clock.median, clock.max);

    tuning::summary const spin = tuning::measure_spin_rate(options);
    HPX_TEST_EQ(spin.count, std::size_t(5));
    HPX_TEST_LT(0.0, spin.median);

    std::vector<tuning::timed_wait> const waits =
        tuning::measure_timed_waits(8.0, options);
    HPX_TEST_EQ(waits.size(), std::size_t(4));    // 1, 2, 4 and 8 us
    for (tuning::timed_wait const& w : waits)
    {
        HPX_TEST_EQ(w.actual_us.count, std::size_t(5));
        HPX_TEST_LT(0.0, w.actual_us.median);
    }
    HPX_TEST_LT(0.0, tuning::shortest_sleep_us(waits));

    tuning::wake_cost const wake = tuning::measure_wake_cost(options);
    HPX_TEST_EQ(wake.asleep_us.count, std::size_t(5));
    HPX_TEST_EQ(wake.spinning_us.count, std::size_t(5));
    HPX_TEST_LTE(0.0, tuning::wake_cost_us(wake));

    // the kernel alone every repeat; the placements a machine has (one core:
    // no other core to spin on, -1); the slowdowns are at least 0
    tuning::spin_cost const cost =
        tuning::measure_spin_cost(hpx::threads::get_topology(), options);
    HPX_TEST_EQ(cost.alone_ms.count, std::size_t(5));
    HPX_TEST_LT(0.0, cost.alone_ms.median);
    std::size_t const cores =
        hpx::threads::get_topology().get_number_of_cores();
    HPX_TEST_EQ(cost.spinning_cores, cores - 1);
    if (cores > 1)
    {
        HPX_TEST_EQ(cost.neighbour_ms.count, std::size_t(5));
        HPX_TEST_EQ(cost.all_others_ms.count, std::size_t(5));
        HPX_TEST_LTE(0.0, cost.neighbour);
        HPX_TEST_LTE(0.0, cost.all_others);
    }
    else
    {
        HPX_TEST_EQ(cost.neighbour, -1.0);
        HPX_TEST_EQ(cost.all_others, -1.0);
    }
    HPX_TEST_LTE(-1.0, cost.sibling);

    return hpx::util::report_errors();
}
