//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An observer that doesn't reply (e.g. because its locality crashed after it
// received an event, and wasn't fenced yet) must not keep the observers on
// other localities from getting the events of the target:
//   - publish_event() notifies the localities at the same time, but still
//     waits for all of them;
//   - publish_heartbeat() doesn't wait at all, and skips an observer that
//     hasn't replied to the previous notification yet.
// Each observer still gets the events in the order they were published.
//
// Runs on two localities: the target and a healthy observer live on locality
// 0, the callback of the stuck observer on locality 1.

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/supervision.hpp>

#include "supervision_test_helpers.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

using hpx::supervision::event;
using hpx::supervision::lifecycle_event_notification;

namespace {

    // The events an observer got, by their sequence numbers.
    struct event_recorder
    {
        mutable hpx::spinlock mtx;
        std::vector<std::uint64_t> sequence_numbers;
        std::vector<event> events;

        void record(lifecycle_event_notification const& n)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            sequence_numbers.push_back(n.event_sequence_number);
            events.push_back(n.event);
        }

        std::size_t size() const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return events.size();
        }

        // Whether the events came in the order they were published.
        bool in_order() const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return std::ranges::is_sorted(sequence_numbers);
        }

        event last() const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return events.empty() ? event::unknown : events.back();
        }

        void reset()
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            sequence_numbers.clear();
            events.clear();
        }
    };

    // Used on locality 1 only: what the stuck observer got, and whether its
    // callback may return.
    event_recorder stuck_recorder;
    std::atomic<bool> released(false);
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Called on locality 1: registers the observer that doesn't return from its
// callback before release() was called.
hpx::id_type register_stuck_observer(
    hpx::id_type const& locality, hpx::id_type const& target)
{
    stuck_recorder.reset();
    // relaxed: nothing else is published through the flag
    released.store(false, std::memory_order_relaxed);

    return hpx::supervision::register_observer(hpx::launch::sync, locality,
        target, [](lifecycle_event_notification const& n) {
            stuck_recorder.record(n);
            wait_until([] { return released.load(std::memory_order_relaxed); },
                std::chrono::seconds(120));
            return true;
        });
}
HPX_PLAIN_ACTION(register_stuck_observer, register_stuck_observer_action)

void release()
{
    released.store(true, std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(release, release_action)

std::size_t stuck_observer_size()
{
    return stuck_recorder.size();
}
HPX_PLAIN_ACTION(stuck_observer_size, stuck_observer_size_action)

bool stuck_observer_in_order()
{
    return stuck_recorder.in_order();
}
HPX_PLAIN_ACTION(stuck_observer_in_order, stuck_observer_in_order_action)

bool stuck_observer_completed()
{
    return stuck_recorder.last() == event::completed;
}
HPX_PLAIN_ACTION(stuck_observer_completed, stuck_observer_completed_action)

///////////////////////////////////////////////////////////////////////////////
// The stuck observer is registered first, so that a delivery to one observer
// after the other would notify it first.
struct observers
{
    hpx::id_type const here = hpx::find_here();
    hpx::id_type const target = make_test_target();
    hpx::id_type stuck;
    hpx::id_type healthy;
    event_recorder recorder;

    explicit observers(hpx::id_type const& remote)
    {
        // No event was published yet, so registering the observers doesn't
        // notify them.
        stuck = register_stuck_observer_action()(remote, here, target);
        healthy = hpx::supervision::register_observer(
            target, [this](lifecycle_event_notification const& n) {
                recorder.record(n);
                return true;
            });
    }
};

// Heartbeats reach the healthy observer although the other one is stuck, and
// none of them is waited for.
void test_heartbeat(hpx::id_type const& remote)
{
    observers o(remote);
    auto const& manager = hpx::supervision::get_supervision_manager();

    constexpr std::size_t heartbeats = 5;
    for (std::size_t i = 0; i != heartbeats; ++i)
    {
        // Would wait for the stuck observer forever, if it did wait: that is
        // released only below.
        HPX_TEST(manager.publish_heartbeat(o.target,
                     i == 0 ? event::started : event::running,
                     1) == hpx::supervision::publish_result::applied);

        // The healthy observer gets each of them, it replies in between.
        HPX_TEST(wait_until([&] { return o.recorder.size() == i + 1; }));

        // It may be skipped if the next heartbeat comes before the reply to
        // this one was processed, so give it some time.
        hpx::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    HPX_TEST(o.recorder.in_order());

    // The stuck observer got the first one only, no others are queued.
    HPX_TEST(
        wait_until([&] { return stuck_observer_size_action()(remote) == 1; }));

    // An event published with publish_event() is delivered to it after the
    // heartbeat it still works on, and is waited for.
    hpx::future<void> completed = hpx::async([&] {
        hpx::supervision::publish_event(o.target, event::completed, 1);
    });
    HPX_TEST(wait_until([&] { return o.recorder.last() == event::completed; }));
    HPX_TEST(!completed.is_ready());
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    release_action()(remote);
    completed.get();
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(2));
    HPX_TEST(stuck_observer_completed_action()(remote));
    HPX_TEST(stuck_observer_in_order_action()(remote));

    hpx::supervision::remove_target(o.target);
}

// publish_event() notifies the healthy observer although the other one is
// stuck, but returns only once both have replied.
void test_publish_event(hpx::id_type const& remote)
{
    observers o(remote);

    hpx::future<void> started = hpx::async(
        [&] { hpx::supervision::publish_event(o.target, event::started, 1); });
    HPX_TEST(wait_until([&] { return o.recorder.size() == 1; }));
    HPX_TEST(!started.is_ready());

    release_action()(remote);
    started.get();
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    hpx::supervision::remove_target(o.target);
}

int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST_EQ(remotes.size(), static_cast<std::size_t>(1));
    if (!remotes.empty())
    {
        HPX_SUPERVISION_TEST_RUN(test_heartbeat, remotes[0]);
        HPX_SUPERVISION_TEST_RUN(test_publish_event, remotes[0]);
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
