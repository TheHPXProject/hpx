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
#include <thread>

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
    HPX_TEST_EQ(r.update(0, 0), std::int64_t(10000));

    // 0.01 percent units, truncated
    HPX_TEST_EQ(r.update(250, 1000), std::int64_t(7500));
    HPX_TEST_EQ(r.update(1000, 1000), std::int64_t(0));
    HPX_TEST_EQ(r.update(1, 3), std::int64_t(6666));
    HPX_TEST_EQ(r.value(), std::int64_t(6666));

    // exec read a little ahead of tfunc: fully busy, never negative
    HPX_TEST_EQ(r.update(1010, 1000), std::int64_t(0));
    HPX_TEST_EQ(r.update(-5, 1000), std::int64_t(10000));
}

void test_idle_worker_is_fully_idle()
{
    // An idle worker's backoff steps move its tfunc time only: an interval
    // with only those in it is fully idle.
    idle_rate_tracker r;
    HPX_TEST_EQ(r.update(400, 1000), std::int64_t(6000));
    HPX_TEST_EQ(r.update(0, 500), std::int64_t(10000));
    HPX_TEST_EQ(r.value(), std::int64_t(10000));
}

void test_no_data_keeps_last_value()
{
    // No time moved (a thread phase that has not ended, or an idle worker
    // between two backoff steps): the interval has no data and the last
    // value stays.
    idle_rate_tracker r;
    HPX_TEST_EQ(r.update(400, 1000), std::int64_t(6000));
    HPX_TEST_EQ(r.update(0, 0), std::int64_t(6000));
    HPX_TEST_EQ(r.update(0, -1), std::int64_t(6000));
    HPX_TEST_EQ(r.value(), std::int64_t(6000));

    // a phase ended (exec moved) but its tfunc is not in yet: no data
    // either
    HPX_TEST_EQ(r.update(10, 0), std::int64_t(6000));

    HPX_TEST_EQ(r.update(750, 1000), std::int64_t(2500));
}

void test_ratio_of_sums()
{
    // A pool's idle rate is the ratio of the summed times, not the average
    // of its workers' rates. Worker 0: 10 of 100 busy (90 percent idle),
    // worker 1: 750 of 1000 busy (25 percent idle).
    idle_rate_tracker w0;
    idle_rate_tracker w1;
    idle_rate_tracker pool;
    HPX_TEST_EQ(w0.update(10, 100), std::int64_t(9000));
    HPX_TEST_EQ(w1.update(750, 1000), std::int64_t(2500));

    // 1 - 760 / 1100 = 30.9 percent, where the average would be 57.5
    HPX_TEST_EQ(pool.update(10 + 750, 100 + 1000), std::int64_t(3090));
}

void test_copy_and_concurrent_updates()
{
    // a copy has the last value (the pool's counter data is copied when it
    // is resized)
    idle_rate_tracker r;
    HPX_TEST_EQ(r.update(400, 1000), std::int64_t(6000));
    idle_rate_tracker copy(r);
    HPX_TEST_EQ(copy.value(), std::int64_t(6000));
    idle_rate_tracker assigned;
    assigned = r;
    HPX_TEST_EQ(assigned.value(), std::int64_t(6000));

    // Two readers update the same tracker at the same time: each gets its own
    // rate, and the last value is one of the two.
    auto const reader = [&r](std::int64_t exec, std::int64_t expected) {
        for (int i = 0; i != 100000; ++i)
        {
            HPX_TEST_EQ(r.update(exec, 1000), expected);
            HPX_TEST_EQ(r.update(0, 0) % 2500, std::int64_t(0));
        }
    };
    std::thread t1(reader, 250, std::int64_t(7500));
    std::thread t2(reader, 500, std::int64_t(5000));
    t1.join();
    t2.join();
    HPX_TEST(r.value() == 7500 || r.value() == 5000);
}

int main()
{
    test_total_delta();
    test_idle_rate();
    test_idle_worker_is_fully_idle();
    test_no_data_keeps_last_value();
    test_ratio_of_sums();
    test_copy_and_concurrent_updates();

    return hpx::util::report_errors();
}
