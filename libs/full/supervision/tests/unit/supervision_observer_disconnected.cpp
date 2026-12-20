//  Copyright (c) 2026 Rohan Pattanayak
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The supervision manager drops an observer whose locality went away instead
// of recording the failed delivery as the target having failed (#7834). It
// tells that apart from the observer's callback throwing by where the error
// was raised: sending to a remote observer that went away fails on the
// manager's own locality, while a callback always throws on the observer's
// locality. These tests make sure a callback throwing
// hpx::error::locality_was_disconnected (say, from a remote call it made
// itself) is not mistaken for its locality going away, for a local observer
// and for a remote one: the observer stays registered. A failed delivery
// never changes the state of the target, whatever the error: events are
// published on the locality that tracks the target, and only redistributed
// to the observers through their callbacks. The observer is created on this
// locality and the target is tracked by each locality in turn.

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/supervision.hpp>

#include "supervision_test_helpers.hpp"

#include <atomic>
#include <cstddef>
#include <memory>

namespace {

    // Callback that is alive and well, but throws the same error a send to a
    // locality that went away reports. Counts its invocations.
    hpx::supervision::lifecycle_callback make_throwing_observer(
        std::shared_ptr<std::atomic<std::size_t>> calls)
    {
        return
            [calls = HPX_MOVE(calls)](
                hpx::supervision::lifecycle_event_notification const&) -> bool {
                calls->fetch_add(1, std::memory_order_relaxed);
                HPX_THROW_EXCEPTION(hpx::error::locality_was_disconnected,
                    "make_throwing_observer", "remote call made by callback");
            };
    }

    // The target kept the state it published, and the observer is still
    // registered.
    void check_unchanged_and_still_registered(hpx::id_type const& locality,
        hpx::id_type const& target, hpx::supervision::event const expected,
        hpx::id_type const& observer_handle)
    {
        auto const state =
            hpx::supervision::query_state(hpx::launch::sync, locality, target);
        HPX_TEST(state.last_event == expected);
        HPX_TEST(!state.ec);

        // a dropped observer's handle would be rejected here
        hpx::error_code ec;
        hpx::supervision::unregister_observer(
            hpx::launch::sync, locality, observer_handle, ec);
        HPX_TEST(!ec);
    }
}    // namespace

// A live event: the throwing callback doesn't change the target's state, as
// for any other exception it throws, and stays registered.
void test_throwing_callback_keeps_target(hpx::id_type const& locality)
{
    hpx::id_type const target = make_test_target();
    auto const calls = std::make_shared<std::atomic<std::size_t>>(0);

    auto const observer_handle = hpx::supervision::register_observer(
        hpx::launch::sync, locality, target, make_throwing_observer(calls));

    auto const result = hpx::supervision::publish_event(
        hpx::launch::sync, locality, target, hpx::supervision::event::started);
    HPX_TEST(result == hpx::supervision::publish_result::applied);
    HPX_TEST_EQ(calls->load(), static_cast<std::size_t>(1));

    check_unchanged_and_still_registered(
        locality, target, hpx::supervision::event::started, observer_handle);
}

// The same for the notification replayed to an observer when it is
// registered for a target that already has state.
void test_throwing_callback_replay_keeps_target(hpx::id_type const& locality)
{
    hpx::id_type const target = make_test_target();
    auto const calls = std::make_shared<std::atomic<std::size_t>>(0);

    reach_running(locality, target);

    // The registration doesn't wait for the replay, and the callback having
    // been called doesn't mean the manager has handled its failure yet. The
    // first_observer activity notification for the target is delivered only
    // after that (see supervision_manager::register_observer()): the state
    // is checked once it has arrived. The failure leaves the state as it is,
    // so there is no state change to wait for instead.
    auto const first_observer_seen = std::make_shared<std::atomic<bool>>(false);
    auto const activity_handle = hpx::supervision::register_activity_observer(
        hpx::launch::sync, locality,
        [first_observer_seen, target](
            hpx::supervision::activity_notification const& notification) {
            if (notification.actor == target &&
                notification.transition ==
                    hpx::supervision::activity_transition::first_observer)
            {
                // release: pairs with the acquire load below, which orders
                // the state check after the delivery
                first_observer_seen->store(true, std::memory_order_release);
            }
            return true;
        });

    auto const observer_handle = hpx::supervision::register_observer(
        hpx::launch::sync, locality, target, make_throwing_observer(calls));

    HPX_TEST(wait_until(
        [&] { return first_observer_seen->load(std::memory_order_acquire); }));
    HPX_TEST_EQ(calls->load(), static_cast<std::size_t>(1));

    check_unchanged_and_still_registered(
        locality, target, hpx::supervision::event::running, observer_handle);

    hpx::supervision::unregister_activity_observer(
        hpx::launch::sync, locality, activity_handle);
}

int hpx_main()
{
    for (auto const& locality : hpx::find_all_localities())
    {
        HPX_SUPERVISION_TEST_RUN(test_throwing_callback_keeps_target, locality);
        HPX_SUPERVISION_TEST_RUN(
            test_throwing_callback_replay_keeps_target, locality);
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
