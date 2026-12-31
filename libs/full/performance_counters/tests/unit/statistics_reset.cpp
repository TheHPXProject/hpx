//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The values of the /statistics counters that show the ends of a distribution,
// and that they start again from the latest value of the base counter after a
// reset, not from their own last result: a maximum could never go down then.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/thread.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>

// The base counter of one test: its value, and how often it was read. Each test
// has its own, as HPX keeps a counter, here a stopped one, under its name.
struct base_counter
{
    std::atomic<std::int64_t> value{1000};
    std::atomic<int> times_read{0};
};

// Returns once the statistics counter has the current value at least n times
void wait_for_samples(base_counter const& base, int const n)
{
    // One more, as a read may still have seen the previous value, and another
    // one, as a value is added to the statistics after it was read
    int const until = base.times_read.load(std::memory_order_acquire) + n + 2;
    while (base.times_read.load(std::memory_order_acquire) < until)
        hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
}

struct expected_values
{
    char const* statistic;
    std::int64_t all;      // of many times 1000, and then many times 10
    std::int64_t later;    // after a reset, with 10 only
};

void test_statistic(expected_values const& t, bool const reset_with_query)
{
    static int count = 0;
    std::string const name = "/test" + std::to_string(count++) + "/value";

    auto const base = std::make_shared<base_counter>();
    hpx::performance_counters::install_counter_type(
        name,
        [base](bool) {
            std::int64_t const value =
                base->value.load(std::memory_order_acquire);
            base->times_read.fetch_add(1, std::memory_order_acq_rel);
            return value;
        },
        "returns a test value");

    hpx::performance_counters::performance_counter const counter(
        "/statistics{" + name + "}/" + t.statistic);
    auto const query = [&counter](bool const reset = false) {
        return counter.get_counter_value(hpx::launch::sync, reset)
            .get_value<std::int64_t>();
    };

    query();    // the counter is there
    base->value.store(10, std::memory_order_release);
    wait_for_samples(*base, 10);

    // a query alone changes nothing
    HPX_TEST_EQ_MSG(query(), t.all, t.statistic);
    wait_for_samples(*base, 3);
    HPX_TEST_EQ_MSG(query(), t.all, t.statistic);

    if (reset_with_query)
    {
        HPX_TEST_EQ_MSG(query(true), t.all, t.statistic);
    }
    else
    {
        counter.reset(hpx::launch::sync);
    }

    wait_for_samples(*base, 3);
    HPX_TEST_EQ_MSG(query(), t.later, t.statistic);

    counter.stop(hpx::launch::sync);
}

int main()
{
    // 1000 is exact here as the largest value, like 10 as the smallest one
    expected_values const expected[] = {
        {"max@1", 1000, 10},
        {"min@1", 10, 10},
        {"percentile@1,100", 1000, 10},
        {"percentile@1,1", 10, 10},
    };

    for (auto const& t : expected)
    {
        test_statistic(t, true);
        test_statistic(t, false);
    }

    return hpx::util::report_errors();
}
#endif
