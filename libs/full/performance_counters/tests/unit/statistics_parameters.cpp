//  Copyright (c) 2026 Agustin Berge
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verifies how the /statistics counters interpret their parameters, a comma
// separated list: the sample interval, the rolling window size (rolling
// statistics only), and whether to reset the base counter.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/performance_counters.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

// the name of a statistics counter reading from a new base counter, which
// records in 'reset' whether it was asked to reset
std::string make_counter_name(std::shared_ptr<std::atomic<bool>> const& reset,
    std::string const& statistic, std::string const& parameters)
{
    static int count = 0;
    std::string const base = "/test" + std::to_string(count++) + "/value";

    hpx::performance_counters::install_counter_type(
        base,
        [reset](bool reset_requested) {
            *reset = reset_requested;
            return std::int64_t(1);
        },
        "returns a test value");

    return "/statistics{" + base + "}/" + statistic + "@" + parameters;
}

struct accepted_case
{
    char const* statistic;
    char const* parameters;
    bool reset;    // whether the base counter has to be reset
};

void test_accepted(accepted_case const& t)
{
    auto reset = std::make_shared<std::atomic<bool>>(false);

    // the counter reads its base counter for the first time while it's created
    hpx::performance_counters::performance_counter counter(
        make_counter_name(reset, t.statistic, t.parameters));
    counter.get_id();

    std::string const what = std::string(t.statistic) + "@" + t.parameters;
    HPX_TEST_EQ_MSG(reset->load(), t.reset, what);

    counter.stop(hpx::launch::sync);
}

struct rejected_case
{
    char const* statistic;
    char const* parameters;
    char const* reason;    // part of the error message
};

void test_rejected(rejected_case const& t)
{
    auto reset = std::make_shared<std::atomic<bool>>(false);
    std::string const name =
        make_counter_name(reset, t.statistic, t.parameters);
    std::string const what = std::string(t.statistic) + "@" + t.parameters;

    bool caught = false;
    try
    {
        hpx::performance_counters::performance_counter counter(name);
        counter.get_id();
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST_EQ_MSG(e.get_error(), hpx::error::bad_parameter, what);
        HPX_TEST_MSG(std::string(e.what()).find(t.reason) != std::string::npos,
            what + ": " + e.what());
    }
    HPX_TEST_MSG(caught, what);
}

int main()
{
    accepted_case const accepted[] = {
        {"max", "1", false},
        {"max", "1,0", false},
        {"max", "1,1", true},
        {"max", "1,7", true},
        // rolling statistics have the window size before the reset flag
        {"rolling_max", "1", false},
        {"rolling_max", "1,2", false},
        {"rolling_max", "1,2,0", false},
        {"rolling_max", "1,2,1", true},
        // so has the percentile
        {"percentile", "1", false},
        {"percentile", "1,50", false},
        {"percentile", "1,100,1", true},
        // anything following the last valid item is ignored
        {"max", "1x", false},
        {"max", "1,", false},
        {"max", "1,x", false},
        {"max", "1,,1", false},
        {"max", "1 ,1", false},
        {"max", "1, 1", false},
        {"max", "1,-1", false},
        {"max", "1;1", false},
        {"max", "1,1x", true},
        {"max", "1,0,x", false},
        {"rolling_max", "1,2x,1", false},
        {"rolling_max", "1,2,1,", true},
    };

    for (auto const& t : accepted)
        test_accepted(t);

    char const* const format = "invalid parameter specification format";
    char const* const too_many = "too many parameter specifications";

    rejected_case const rejected[] = {
        // the first item is not a number
        {"max", "x", format},
        {"max", ",1", format},
        {"max", " 1", format},
        {"max", "+1", format},
        {"max", "-1", format},
        {"max", "4294967296", format},    // does not fit into 32 bits
        // too many items
        {"max", "1,0,0", too_many},
        {"rolling_max", "1,2,0,0", too_many},
        // invalid values
        {"max", "0", "base interval is specified to be zero"},
        {"rolling_max", "1,0", "base rolling window size is specified"},
        {"percentile", "1,99,0,0", too_many},
        {"percentile", "1,0", "the percentile has to be between 1 and 100"},
        {"percentile", "1,101", "the percentile has to be between 1 and 100"},
    };

    for (auto const& t : rejected)
        test_rejected(t);

    return hpx::util::report_errors();
}
#endif
