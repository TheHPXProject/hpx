//  Copyright (c) 2026 Jun Wu Wang
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Tests that HPX_CONTRACT_ASSERT rejects size == 0 in bounded channel
// constructors when running in fallback contracts mode.

#include <hpx/contracts.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/synchronization/channel_mpmc.hpp>
#include <hpx/synchronization/channel_mpsc.hpp>
#include <hpx/synchronization/channel_spsc.hpp>

#include <string>

namespace {
    using hpx::lcos::local::channel_mode;
    using hpx::lcos::local::channel_mpmc;
    using hpx::lcos::local::channel_mpsc;
    using hpx::lcos::local::channel_spsc;

    int handler_call_count{0};
    std::string last_condition;
    auto last_mode{hpx::contracts::detection_mode::unknown};

    void recording_handler(hpx::contracts::contract_violation const& info)
    {
        ++handler_call_count;
        last_condition = info.condition();
        last_mode = info.detection_mode();
    }

    template <typename Channel>
    void test_zero_size(int expected_call_count)
    {
        last_condition.clear();
        last_mode = hpx::contracts::detection_mode::unknown;

        // This should trigger HPX_CONTRACT_ASSERT(size != 0), thus calling the
        // violation handler
        Channel ch{0};

        HPX_TEST_EQ(handler_call_count, expected_call_count);
        HPX_TEST_EQ(last_condition, std::string("size != 0"));
        HPX_TEST(last_mode == hpx::contracts::detection_mode::predicate_false);
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Checks that valid constructions do not trigger the handler
void test_valid_constructions()
{
    channel_mpmc<int> mpmc{1};
    channel_mpsc<int> mpsc{1};
    channel_mpsc<int, channel_mode::dont_support_close> mpsc_noclose{1};
    channel_spsc<int> spsc{1};
    channel_spsc<int, channel_mode::dont_support_close> spsc_noclose{1};
    HPX_TEST_EQ(handler_call_count, 0);
}

///////////////////////////////////////////////////////////////////////////////
// Checks that invalid (size == 0) constructions trigger "size != 0"
void test_zero_size_constructions()
{
    test_zero_size<channel_mpmc<int>>(1);
    test_zero_size<channel_mpsc<int>>(2);
    test_zero_size<channel_mpsc<int, channel_mode::dont_support_close>>(3);
    test_zero_size<channel_spsc<int>>(4);
    test_zero_size<channel_spsc<int, channel_mode::dont_support_close>>(5);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    // Sets the violation handler to record calls and saves the previous
    // handler to restore later
    auto const prev_handler{
        hpx::contracts::set_violation_handler(recording_handler)};

    test_valid_constructions();
    test_zero_size_constructions();

    // Restores the previous violation handler
    hpx::contracts::set_violation_handler(prev_handler);

    return hpx::local::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(hpx::local::init(hpx_main, argc, argv), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
