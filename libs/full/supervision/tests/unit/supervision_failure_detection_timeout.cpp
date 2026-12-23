//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The failure-detection timeout: read from the configuration entry
// hpx.supervision.failure_detection_timeout on every locality, changed by
// set_failure_detection_timeout() on the calling locality only, and used by
// await_terminal() if no timeout is given. The test is started with the entry
// set to configured_timeout (see CMakeLists.txt).

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/supervision.hpp>

#include "supervision_test_helpers.hpp"

#include <chrono>
#include <cstdint>

// the value of hpx.supervision.failure_detection_timeout in CMakeLists.txt
constexpr std::chrono::milliseconds configured_timeout{4321};

// This locality's failure-detection timeout, in milliseconds
std::int64_t get_timeout_ms()
{
    return hpx::supervision::get_failure_detection_timeout().count();
}
HPX_PLAIN_ACTION(get_timeout_ms, get_timeout_ms_action)

// ============================================================================
// Test Cases
// ============================================================================

// Every locality reads the timeout from its configuration
void test_configured_on_every_locality()
{
    for (hpx::id_type const& locality : hpx::find_all_localities())
    {
        HPX_TEST_EQ(hpx::sync<get_timeout_ms_action>(locality),
            configured_timeout.count());
    }
}

// set_failure_detection_timeout() changes the timeout of this locality only,
// ignores a timeout that isn't positive, and bounds one that is too long
void test_set_changes_this_locality_only()
{
    // more than a day, and more than a steady clock counting nanoseconds can
    // hold: used as the longest timeout
    hpx::supervision::set_failure_detection_timeout(
        std::chrono::milliseconds(9223372036855));
    HPX_TEST_EQ(get_timeout_ms(),
        hpx::supervision::max_failure_detection_timeout.count());

    // and so is a waiter that waits for that long
    {
        hpx::id_type const here = hpx::find_here();
        hpx::id_type const target = make_test_target();
        reach_running(here, target);
        auto f = hpx::supervision::await_terminal(here, target);
        HPX_TEST(f.wait_for(std::chrono::milliseconds(100)) ==
            hpx::future_status::timeout);
        hpx::supervision::remove_target(here, target).get();
    }

    hpx::supervision::set_failure_detection_timeout(
        std::chrono::milliseconds(1234));
    HPX_TEST_EQ(get_timeout_ms(), std::int64_t(1234));

    hpx::supervision::set_failure_detection_timeout(
        std::chrono::milliseconds(0));
    HPX_TEST_EQ(get_timeout_ms(), std::int64_t(1234));
    hpx::supervision::set_failure_detection_timeout(
        std::chrono::milliseconds(-5));
    HPX_TEST_EQ(get_timeout_ms(), std::int64_t(1234));

    for (hpx::id_type const& locality : hpx::find_remote_localities())
    {
        HPX_TEST_EQ(hpx::sync<get_timeout_ms_action>(locality),
            configured_timeout.count());
    }

    hpx::supervision::set_failure_detection_timeout(configured_timeout);
}

// A waiter registered without a timeout expires after this locality's
// failure-detection timeout, as one registered with that timeout would (see
// test_await_terminal_abandoned_waiter_expires)
void test_await_terminal_default_follows_timeout()
{
    hpx::id_type const here = hpx::find_here();
    hpx::supervision::set_failure_detection_timeout(
        std::chrono::milliseconds(20));

    hpx::id_type const target = make_test_target();
    reach_running(here, target);

    // (the waiter may have expired already when this returns)
    auto f = hpx::supervision::await_terminal(here, target);

    // Well after the timeout, the background sweep has invalidated the
    // waiter; an unrelated event triggers the opportunistic sweep as well.
    hpx::this_thread::sleep_for(std::chrono::milliseconds(200));
    reach_running(here, make_test_target());

    HPX_TEST(f.wait_for(std::chrono::seconds(10)) == hpx::future_status::ready);
    bool expired = false;
    try
    {
        f.get();
    }
    catch (hpx::exception const& e)
    {
        expired = e.get_error() == hpx::error::future_cancelled;
    }
    HPX_TEST(expired);

    hpx::supervision::set_failure_detection_timeout(configured_timeout);
}

// ============================================================================
// Main Test Entry Point
// ============================================================================

int hpx_main()
{
    HPX_SUPERVISION_TEST_RUN(test_configured_on_every_locality);
    HPX_SUPERVISION_TEST_RUN(test_set_changes_this_locality_only);
    HPX_SUPERVISION_TEST_RUN(test_await_terminal_default_follows_timeout);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // Without a runtime, the timeout is the default. This must not stick:
    // once the runtime runs, its configuration applies (see
    // test_configured_on_every_locality).
    HPX_TEST_EQ(hpx::supervision::get_failure_detection_timeout().count(),
        hpx::supervision::default_failure_detection_timeout.count());

    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
