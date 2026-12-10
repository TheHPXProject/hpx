//  Copyright (c) 2026 Vansh Dobhal
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The arithmetic shared by the idle-rate counters and the readers of thread
// pool statistics: deltas of cumulative totals, the idle rate as the ratio of
// summed times, and what an interval in which no time passed gives.

#include <hpx/modules/testing.hpp>
#include <hpx/modules/threading_base.hpp>

#include <cstdint>

using hpx::threads::idle_rate_tracker;
using hpx::threads::total_delta;

void test_total_delta()
{
    HPX_TEST_EQ(total_delta(150, 100), std::int64_t(50));
    HPX_TEST_EQ(total_delta(100, 100), std::int64_t(0));

    // another reader reset the total in between: what was read is new
    HPX_TEST_EQ(total_delta(30, 100), std::int64_t(30));

    static_assert(total_delta(7, 2) == 5);
}

void test_idle_rate()
{
    idle_rate_tracker r;

    // nothing measured yet: fully idle
    HPX_TEST_EQ(r.value(), std::int64_t(10000));
    HPX_TEST_EQ(r.update(0, 0, false), std::int64_t(10000));

    // 0.01 percent units, truncated; with time in the interval the running
    // flag doesn't matter
    HPX_TEST_EQ(r.update(250, 1000, false), std::int64_t(7500));
    HPX_TEST_EQ(r.update(0, 1000, true), std::int64_t(10000));
    HPX_TEST_EQ(r.update(1000, 1000, false), std::int64_t(0));
    HPX_TEST_EQ(r.update(1, 3, true), std::int64_t(6666));
    HPX_TEST_EQ(r.value(), std::int64_t(6666));

    // exec read a little ahead of tfunc: fully busy, never negative
    HPX_TEST_EQ(r.update(1010, 1000, false), std::int64_t(0));
    HPX_TEST_EQ(r.update(-5, 1000, false), std::int64_t(10000));
}

void test_no_data_running_keeps_last_value()
{
    // No time moved while a thread is still running: the interval has no
    // data and the last value stays.
    idle_rate_tracker r;
    HPX_TEST_EQ(r.update(400, 1000, false), std::int64_t(6000));
    HPX_TEST_EQ(r.update(0, 0, true), std::int64_t(6000));
    HPX_TEST_EQ(r.update(0, -1, true), std::int64_t(6000));
    HPX_TEST_EQ(r.value(), std::int64_t(6000));

    // a phase ended (exec moved) but its tfunc is not in yet: no data
    // either, even though nothing runs now
    HPX_TEST_EQ(r.update(10, 0, false), std::int64_t(6000));

    HPX_TEST_EQ(r.update(750, 1000, true), std::int64_t(2500));
}

void test_no_data_idle_is_fully_idle()
{
    // No time moved and nothing runs: the workers were idle
    idle_rate_tracker r;
    HPX_TEST_EQ(r.update(400, 1000, false), std::int64_t(6000));
    HPX_TEST_EQ(r.update(0, 0, false), std::int64_t(10000));
    HPX_TEST_EQ(r.value(), std::int64_t(10000));

    // that is now the last value, kept while a thread runs
    HPX_TEST_EQ(r.update(0, 0, true), std::int64_t(10000));
}

void test_ratio_of_sums()
{
    // A pool's idle rate is the ratio of the summed times, not the average
    // of its workers' rates. Worker 0: 10 of 100 busy (90 percent idle),
    // worker 1: 750 of 1000 busy (25 percent idle).
    idle_rate_tracker w0;
    idle_rate_tracker w1;
    idle_rate_tracker pool;
    HPX_TEST_EQ(w0.update(10, 100, false), std::int64_t(9000));
    HPX_TEST_EQ(w1.update(750, 1000, false), std::int64_t(2500));

    // 1 - 760 / 1100 = 30.9 percent, where the average would be 57.5
    HPX_TEST_EQ(pool.update(10 + 750, 100 + 1000, false), std::int64_t(3090));
}

int main()
{
    test_total_delta();
    test_idle_rate();
    test_no_data_running_keeps_last_value();
    test_no_data_idle_is_fully_idle();
    test_ratio_of_sums();

    return hpx::util::report_errors();
}
