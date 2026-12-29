//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// An observer that doesn't reply (e.g. because its callback never returns, or
// because its locality crashed after it received an event, and wasn't fenced
// yet) must not keep the other observers from getting the events of the
// target, neither those on other localities nor those on its own (#9037):
//   - publish_event() notifies the observers at the same time, but still
//     waits for all of them;
//   - publish_heartbeat() doesn't wait at all, not even for the activity
//     observers, and skips an observer that hasn't replied to all earlier
//     events yet, if the heartbeat repeats the current state (one that changes
//     it is delivered in order instead, see supervision_delivery_order.cpp).
//     The heartbeats here repeat started.
// Each observer still gets the events in the order they were published.
//
// Runs on two localities: the target and a healthy observer live on locality
// 0, the callback of the stuck observer on locality 1, next to another healthy
// one (the neighbor).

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
#include <memory>
#include <mutex>
#include <optional>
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

    // Used on locality 1 only: what the stuck observer and the one next to it
    // got, and whether the callback of the stuck one may return.
    event_recorder stuck_recorder;
    event_recorder neighbor_recorder;
    std::atomic<bool> released(false);
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Called on locality 1: registers the observer that doesn't return from its
// callback before release() was called, and one that returns right away.
hpx::id_type register_stuck_observer(hpx::id_type const& locality,
    hpx::id_type const& target, std::optional<std::uint64_t> const epoch_filter)
{
    stuck_recorder.reset();
    neighbor_recorder.reset();
    released.store(false, std::memory_order_release);

    // Registered first, so that a delivery to one observer after the other
    // would notify the neighbor only after it.
    hpx::id_type const stuck = hpx::supervision::register_observer(
        hpx::launch::sync, locality, target,
        [](lifecycle_event_notification const& n) {
            stuck_recorder.record(n);
            wait_until([] { return released.load(std::memory_order_acquire); },
                std::chrono::seconds(120));
            return true;
        },
        epoch_filter);

    hpx::supervision::register_observer(hpx::launch::sync, locality, target,
        [](lifecycle_event_notification const& n) {
            neighbor_recorder.record(n);
            return true;
        });
    return stuck;
}
HPX_PLAIN_ACTION(register_stuck_observer, register_stuck_observer_action)

void release()
{
    released.store(true, std::memory_order_release);
}
HPX_PLAIN_ACTION(release, release_action)

std::size_t stuck_observer_size()
{
    return stuck_recorder.size();
}
HPX_PLAIN_ACTION(stuck_observer_size, stuck_observer_size_action)

std::size_t neighbor_size()
{
    return neighbor_recorder.size();
}
HPX_PLAIN_ACTION(neighbor_size, neighbor_size_action)

bool neighbor_in_order()
{
    return neighbor_recorder.in_order();
}
HPX_PLAIN_ACTION(neighbor_in_order, neighbor_in_order_action)

event neighbor_last()
{
    return neighbor_recorder.last();
}
HPX_PLAIN_ACTION(neighbor_last, neighbor_last_action)

bool stuck_observer_in_order()
{
    return stuck_recorder.in_order();
}
HPX_PLAIN_ACTION(stuck_observer_in_order, stuck_observer_in_order_action)

event stuck_observer_last()
{
    return stuck_recorder.last();
}
HPX_PLAIN_ACTION(stuck_observer_last, stuck_observer_last_action)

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

    explicit observers(hpx::id_type const& remote, bool const replay = false,
        std::optional<std::uint64_t> const stuck_epoch = std::nullopt)
    {
        // Registering the observers notifies them of the target's current
        // state, but only if an event was published already.
        if (replay)
        {
            hpx::supervision::publish_event(target, event::started, 1);
        }
        stuck =
            register_stuck_observer_action()(remote, here, target, stuck_epoch);
        healthy = hpx::supervision::register_observer(
            target, [this](lifecycle_event_notification const& n) {
                recorder.record(n);
                return true;
            });
    }
};

// Publishes heartbeats until the healthy observer and the neighbor of the stuck
// one got 'count' more of them each. A heartbeat that comes before the reply to
// the previous one was processed is skipped, so not every one of them may reach
// an observer. They repeat the current state of the target (started): a
// heartbeat that changed it would be delivered to every observer, in order, not
// skipped.
void publish_heartbeats(observers& o, hpx::id_type const& remote,
    std::size_t const count, std::uint64_t const epoch = 1)
{
    auto const& manager = hpx::supervision::get_supervision_manager();

    std::size_t const expected = o.recorder.size() + count;
    std::size_t const neighbor_expected =
        neighbor_size_action()(remote) + count;
    HPX_TEST(wait_until([&] {
        // Would wait for the stuck observer forever, if it did wait: that is
        // released only later.
        HPX_TEST(manager.publish_heartbeat(o.target, event::started, epoch) ==
            hpx::supervision::publish_result::applied);
        return o.recorder.size() >= expected &&
            neighbor_size_action()(remote) >= neighbor_expected;
    }));
    HPX_TEST(o.recorder.in_order());
    HPX_TEST(neighbor_in_order_action()(remote));
}

// Heartbeats reach the healthy observers although the other one is stuck, and
// none of them is waited for.
void test_heartbeat(hpx::id_type const& remote)
{
    observers o(remote);

    HPX_TEST(
        hpx::supervision::get_supervision_manager().publish_heartbeat(o.target,
            event::started, 1) == hpx::supervision::publish_result::applied);
    HPX_TEST(
        wait_until([&] { return stuck_observer_size_action()(remote) == 1; }));

    publish_heartbeats(o, remote, 5);

    // The stuck observer got the first one only, no others are queued.
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    // An event published with publish_event() is delivered to it after the
    // heartbeat it still works on, and is waited for. (failed: the target is
    // still at started, which can't go to completed.)
    hpx::future<void> failed = hpx::async(
        [&] { hpx::supervision::publish_event(o.target, event::failed, 1); });
    HPX_TEST(wait_until([&] { return o.recorder.last() == event::failed; }));
    HPX_TEST(wait_until(
        [&] { return neighbor_last_action()(remote) == event::failed; }));
    HPX_TEST(!failed.is_ready());
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    release_action()(remote);
    failed.get();
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(2));
    HPX_TEST(stuck_observer_last_action()(remote) == event::failed);
    HPX_TEST(stuck_observer_in_order_action()(remote));

    hpx::supervision::remove_target(o.target);
}

// publish_event() notifies the healthy observers although the other one is
// stuck, but returns only once all have replied.
void test_publish_event(hpx::id_type const& remote)
{
    observers o(remote);

    hpx::future<void> started = hpx::async(
        [&] { hpx::supervision::publish_event(o.target, event::started, 1); });
    HPX_TEST(wait_until([&] { return o.recorder.size() == 1; }));
    HPX_TEST(
        wait_until([&] { return stuck_observer_size_action()(remote) == 1; }));
    HPX_TEST(wait_until([&] { return neighbor_size_action()(remote) == 1; }));
    HPX_TEST(!started.is_ready());

    // Heartbeats skip the observer that is still busy with this event.
    publish_heartbeats(o, remote, 3);
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    release_action()(remote);
    started.get();
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    // Waits for the last heartbeat as well, whose callback uses o. (failed:
    // the target is still at started, which can't go to completed.)
    hpx::supervision::publish_event(o.target, event::failed, 1);
    HPX_TEST(stuck_observer_last_action()(remote) == event::failed);
    HPX_TEST(stuck_observer_in_order_action()(remote));

    hpx::supervision::remove_target(o.target);
}

// Heartbeats skip an observer as well if it is still busy with the target's
// current state, which it got when it was registered.
void test_replay(hpx::id_type const& remote)
{
    observers o(remote, true);

    HPX_TEST(
        wait_until([&] { return stuck_observer_size_action()(remote) == 1; }));
    HPX_TEST(wait_until([&] { return neighbor_size_action()(remote) == 1; }));

    publish_heartbeats(o, remote, 3);
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    // (failed: the target is still at started, which can't go to completed)
    release_action()(remote);
    hpx::supervision::publish_event(o.target, event::failed, 1);
    HPX_TEST(neighbor_last_action()(remote) == event::failed);
    HPX_TEST(stuck_observer_last_action()(remote) == event::failed);
    HPX_TEST(stuck_observer_in_order_action()(remote));

    hpx::supervision::remove_target(o.target);
}

// An event published while an observer is still busy with the target's
// current state is delivered to it only after that, also if this takes longer
// than the supervision manager waits before it checks whether the observer's
// locality can still be reached (see
// supervision_manager::wait_for_initial_notification()): that locality is
// alive, so the observer is kept, and gets the event once it has returned.
void test_replay_published_event(hpx::id_type const& remote)
{
    observers o(remote, true);

    HPX_TEST(
        wait_until([&] { return stuck_observer_size_action()(remote) == 1; }));
    HPX_TEST(wait_until([&] { return neighbor_size_action()(remote) == 1; }));
    HPX_TEST(stuck_observer_last_action()(remote) == event::started);

    hpx::future<void> running = hpx::async(
        [&] { hpx::supervision::publish_event(o.target, event::running, 1); });
    HPX_TEST(wait_until([&] { return o.recorder.last() == event::running; }));
    HPX_TEST(wait_until([&] { return neighbor_size_action()(remote) == 2; }));

    // several times as long as the supervision manager waits between two
    // checks of the observer's locality: a live observer is kept however long
    // it takes (this doesn't check that probes were answered meanwhile)
    hpx::this_thread::sleep_for(std::chrono::seconds(4));
    HPX_TEST(!running.is_ready());
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    release_action()(remote);
    running.get();
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(2));
    HPX_TEST(stuck_observer_last_action()(remote) == event::running);

    // the observer is still registered and gets the next event as well
    hpx::supervision::publish_event(o.target, event::completed, 1);
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(3));
    HPX_TEST(stuck_observer_completed_action()(remote));
    HPX_TEST(stuck_observer_in_order_action()(remote));

    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::supervision::unregister_observer(o.stuck, ec);
    HPX_TEST(!ec);

    hpx::supervision::remove_target(o.target);
}

// The same if the observer that is still busy is scoped to an earlier epoch,
// and doesn't get the heartbeats itself.
void test_replay_earlier_epoch(hpx::id_type const& remote)
{
    observers o(remote, true, 1);

    HPX_TEST(
        wait_until([&] { return stuck_observer_size_action()(remote) == 1; }));
    HPX_TEST(wait_until([&] { return neighbor_size_action()(remote) == 1; }));

    // Not sent to the stuck observer, and so not waiting for it.
    hpx::supervision::publish_event(o.target, event::started, 2);
    HPX_TEST_EQ(neighbor_size_action()(remote), static_cast<std::size_t>(2));

    publish_heartbeats(o, remote, 3, 2);

    // (failed: the target is still at started, which can't go to completed)
    release_action()(remote);
    hpx::supervision::publish_event(o.target, event::failed, 2);
    HPX_TEST(neighbor_last_action()(remote) == event::failed);
    HPX_TEST_EQ(
        stuck_observer_size_action()(remote), static_cast<std::size_t>(1));

    hpx::supervision::remove_target(o.target);
}

// The first event of a target notifies the activity observers. A heartbeat
// doesn't wait for them either.
void test_activity_observer()
{
    hpx::id_type const target = make_test_target();

    // Shared with the callback, nothing below waits for it to return.
    struct flags
    {
        std::atomic<bool> called{false};
        std::atomic<bool> may_return{false};
    };
    auto const state = std::make_shared<flags>();

    hpx::id_type const handle = hpx::supervision::register_activity_observer(
        [target, state](hpx::supervision::activity_notification const& n) {
            if (n.actor != target ||
                n.state != hpx::supervision::activity_state::active)
            {
                return true;
            }
            state->called.store(true, std::memory_order_release);
            // If this times out, the check below proves nothing.
            HPX_TEST(wait_until([&] {
                return state->may_return.load(std::memory_order_acquire);
            }));
            return true;
        });

    hpx::future<void> published = hpx::async([&] {
        hpx::supervision::get_supervision_manager().publish_heartbeat(
            target, event::started, 1);
    });
    HPX_TEST(wait_until(
        [&] { return state->called.load(std::memory_order_acquire); }));
    // well before the callback gives up waiting
    HPX_TEST(published.wait_for(std::chrono::seconds(10)) ==
        hpx::future_status::ready);

    state->may_return.store(true, std::memory_order_release);
    published.get();

    hpx::supervision::remove_target(target);
    hpx::supervision::unregister_activity_observer(handle);
}

int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST_EQ(remotes.size(), static_cast<std::size_t>(1));
    if (!remotes.empty())
    {
        HPX_SUPERVISION_TEST_RUN(test_heartbeat, remotes[0]);
        HPX_SUPERVISION_TEST_RUN(test_publish_event, remotes[0]);
        HPX_SUPERVISION_TEST_RUN(test_replay, remotes[0]);
        HPX_SUPERVISION_TEST_RUN(test_replay_published_event, remotes[0]);
        HPX_SUPERVISION_TEST_RUN(test_replay_earlier_epoch, remotes[0]);
        HPX_SUPERVISION_TEST_RUN(test_activity_observer);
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
