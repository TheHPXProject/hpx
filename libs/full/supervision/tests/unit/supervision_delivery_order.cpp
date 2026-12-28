//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The order in which an observer gets the events of a target that are published
// while it is stuck with an event published in the background:
//   - a heartbeat that changes the state of the target is delivered after the
//     stuck event, not skipped (only a heartbeat that repeats the current
//     state may be skipped);
//   - a terminal event published synchronously may overtake the stuck event
//     (it isn't ordered against events published in the background), but the
//     observer never gets a non-terminal event of that epoch after it;
//   - a synchronous publication that opens a new epoch is delivered after the
//     stuck event of the old epoch, and so is the synchronous publication that
//     follows it in the new epoch (it must not overtake either).
// Another observer on the same locality gets all events meanwhile, it doesn't
// wait for the stuck one.
//
// And, without a stuck observer: an agent that observes two targets (through
// supervision_manager::register_observer()) still gets the events of one
// after the other has ended.
//
// All observers live on this locality. The stuck observer is registered
// first, a delivery to one observer after the other would notify it before the
// recording one.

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
#include <utility>
#include <vector>

using hpx::supervision::event;
using hpx::supervision::lifecycle_event_notification;

namespace {

    // How long to wait for an event that must arrive: generous, for loaded
    // CI machines.
    constexpr std::chrono::seconds arrival_timeout{10};

    // The events an observer got, with their epochs, in the order it got
    // them.
    struct event_recorder
    {
        mutable hpx::spinlock mtx;
        std::vector<std::pair<event, std::uint64_t>> events;

        void record(lifecycle_event_notification const& n)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            events.emplace_back(n.event, n.epoch);
        }

        // The position of the first (ev, epoch), or events.size().
        std::size_t find(event const ev, std::uint64_t const epoch) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return static_cast<std::size_t>(
                std::ranges::find(events, std::make_pair(ev, epoch)) -
                events.begin());
        }

        bool got(event const ev, std::uint64_t const epoch) const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return std::ranges::find(events, std::make_pair(ev, epoch)) !=
                events.end();
        }

        std::size_t size() const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return events.size();
        }

        std::pair<event, std::uint64_t> last() const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return events.empty() ?
                std::make_pair(event::unknown, static_cast<std::uint64_t>(0)) :
                events.back();
        }
    };

    // An observer whose callback doesn't return for one event (stuck_on, of
    // the given epoch) before it is released. entered is set once it got that
    // event. received has all events it got, in the order its callback was
    // entered.
    struct stuck_observer
    {
        event stuck_on;
        std::uint64_t epoch;
        std::atomic<bool> entered{false};
        std::atomic<bool> released{false};
        event_recorder received;

        bool operator()(lifecycle_event_notification const& n)
        {
            received.record(n);
            if (n.event == stuck_on && n.epoch == epoch)
            {
                entered.store(true, std::memory_order_release);
                wait_until(
                    [&] { return released.load(std::memory_order_acquire); },
                    std::chrono::seconds(120));
            }
            return true;
        }
    };

    // Registers the stuck observer and then the recording one for target.
    std::pair<hpx::id_type, hpx::id_type> register_observers(
        hpx::id_type const& target,
        std::shared_ptr<stuck_observer> const& stuck,
        std::shared_ptr<event_recorder> const& recorder)
    {
        hpx::id_type const stuck_handle = hpx::supervision::register_observer(
            target, [stuck](lifecycle_event_notification const& n) {
                return (*stuck)(n);
            });
        hpx::id_type const recorder_handle =
            hpx::supervision::register_observer(
                target, [recorder](lifecycle_event_notification const& n) {
                    recorder->record(n);
                    return true;
                });
        return {stuck_handle, recorder_handle};
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// A heartbeat that changes the state is delivered in order, not skipped.
void test_changing_heartbeat_is_delivered()
{
    hpx::id_type const here = hpx::find_here();
    hpx::id_type const target = make_test_target();
    reach_running(here, target);

    auto const stuck = std::make_shared<stuck_observer>();
    stuck->stuck_on = event::losing_locality;
    stuck->epoch = 0;
    auto const recorder = std::make_shared<event_recorder>();
    auto const [stuck_handle, recorder_handle] =
        register_observers(target, stuck, recorder);
    HPX_TEST(wait_until([&] { return recorder->got(event::running, 0); }));

    // a suspicion, published in the background: the stuck observer gets
    // stuck with it
    HPX_TEST(
        hpx::supervision::publish_event(here, target, event::losing_locality)
            .get() == hpx::supervision::publish_result::applied);
    HPX_TEST(wait_until(
        [&] { return stuck->entered.load(std::memory_order_acquire); }));

    // a heartbeat that clears it, while that observer is busy
    HPX_TEST(
        hpx::supervision::get_supervision_manager().publish_heartbeat(target,
            event::running, 0) == hpx::supervision::publish_result::applied);

    // an observer gets the suspicion and then the heartbeat that cleared it
    auto const got_both = [](event_recorder const& r) {
        return r.last() ==
            std::make_pair(event::running, static_cast<std::uint64_t>(0)) &&
            r.got(event::losing_locality, 0);
    };

    // the recording one doesn't wait for the stuck one, which gets the
    // heartbeat once it has returned
    HPX_TEST(wait_until([&] { return got_both(*recorder); }, arrival_timeout));
    HPX_TEST(!got_both(stuck->received));

    stuck->released.store(true, std::memory_order_release);
    HPX_TEST(
        wait_until([&] { return got_both(stuck->received); }, arrival_timeout));

    hpx::supervision::unregister_observer(stuck_handle);
    hpx::supervision::unregister_observer(recorder_handle);
}

// A terminal event that overtakes a non-terminal one of its epoch: the
// non-terminal one is not delivered after it.
void test_no_event_after_terminal()
{
    hpx::id_type const here = hpx::find_here();
    hpx::id_type const target = make_test_target();
    reach_running(here, target);

    auto const stuck = std::make_shared<stuck_observer>();
    stuck->stuck_on = event::losing_locality;
    stuck->epoch = 0;
    auto const recorder = std::make_shared<event_recorder>();
    auto const [stuck_handle, recorder_handle] =
        register_observers(target, stuck, recorder);
    HPX_TEST(wait_until([&] { return recorder->got(event::running, 0); }));

    // a suspicion, published in the background, the observer gets stuck with
    // it
    auto const& manager = hpx::supervision::get_supervision_manager();
    HPX_TEST(manager.publish_event_tracked(target, event::losing_locality, 0)
                 .result == hpx::supervision::publish_result::applied);
    HPX_TEST(wait_until(
        [&] { return stuck->entered.load(std::memory_order_acquire); }));

    // the event that clears it waits for the stuck observer (tracked, to know
    // when its delivery is done)
    auto const cleared =
        manager.publish_event_tracked(target, event::running, 0);
    HPX_TEST(cleared.result == hpx::supervision::publish_result::applied);
    HPX_TEST(cleared.delivered.valid() && !cleared.delivered.is_ready());

    // the recording observer gets both, it isn't busy with them anymore when
    // the terminal event comes
    HPX_TEST(wait_until(
        [&] {
            return recorder->got(event::losing_locality, 0) &&
                recorder->last() ==
                std::make_pair(event::running, static_cast<std::uint64_t>(0));
        },
        arrival_timeout));

    // the terminal event, published synchronously, overtakes it
    HPX_TEST(hpx::supervision::publish_event(hpx::launch::sync, here, target,
                 event::failed) == hpx::supervision::publish_result::applied);
    HPX_TEST(stuck->received.got(event::failed, 0));
    HPX_TEST(recorder->got(event::failed, 0));

    // the delivery of the overtaken event finishes, no observer sees it after
    // the terminal one
    stuck->released.store(true, std::memory_order_release);
    HPX_TEST(cleared.delivered.valid() &&
        cleared.delivered.wait_for(arrival_timeout) ==
            hpx::future_status::ready);
    auto const failed =
        std::make_pair(event::failed, static_cast<std::uint64_t>(0));
    HPX_TEST(stuck->received.last() == failed);
    HPX_TEST(recorder->last() == failed);

    hpx::supervision::unregister_observer(stuck_handle);
    hpx::supervision::unregister_observer(recorder_handle);
}

// A new epoch opened synchronously is delivered after the end of the old one,
// which is still being delivered in the background.
void test_new_epoch_after_old_terminal()
{
    hpx::id_type const here = hpx::find_here();
    hpx::id_type const target = make_test_target();
    reach_running_at_epoch(here, target, 1);

    auto const stuck = std::make_shared<stuck_observer>();
    stuck->stuck_on = event::completed;
    stuck->epoch = 1;
    auto const recorder = std::make_shared<event_recorder>();
    auto const [stuck_handle, recorder_handle] =
        register_observers(target, stuck, recorder);
    HPX_TEST(wait_until([&] { return recorder->got(event::running, 1); }));

    // the old epoch ends, published in the background (as a leaving
    // locality does), and its delivery is stuck
    auto const completed =
        hpx::supervision::get_supervision_manager().publish_event_tracked(
            target, event::completed, 1);
    HPX_TEST(completed.result == hpx::supervision::publish_result::applied);
    HPX_TEST(wait_until(
        [&] { return stuck->entered.load(std::memory_order_acquire); }));

    // a new epoch, opened synchronously (as a locality that joins again
    // does), and its next event, published synchronously as well while the
    // old epoch's end is still stuck
    HPX_TEST(
        hpx::supervision::publish_event(hpx::launch::sync, here, target,
            event::started, 2) == hpx::supervision::publish_result::applied);
    HPX_TEST(
        hpx::supervision::publish_event(hpx::launch::sync, here, target,
            event::running, 2) == hpx::supervision::publish_result::applied);

    // an observer gets the end of the old epoch first, then the new epoch's
    // events in the order they were published
    auto const check_order = [](event_recorder const& r) {
        HPX_TEST(wait_until(
            [&] {
                return r.got(event::completed, 1) && r.got(event::started, 2) &&
                    r.got(event::running, 2);
            },
            arrival_timeout));
        HPX_TEST_LT(r.find(event::completed, 1), r.find(event::started, 2));
        HPX_TEST_LT(r.find(event::started, 2), r.find(event::running, 2));
    };

    // the recording one doesn't wait for the stuck one, which gets the new
    // epoch's events only once it has returned
    check_order(*recorder);
    HPX_TEST(!stuck->received.got(event::started, 2));

    stuck->released.store(true, std::memory_order_release);
    check_order(stuck->received);

    hpx::supervision::unregister_observer(stuck_handle);
    hpx::supervision::unregister_observer(recorder_handle);
}

// An agent that observes two targets: the end of one doesn't hide the
// events of the other, as the agent drops outdated events per target.
void test_terminal_latch_per_target()
{
    hpx::id_type const here = hpx::find_here();
    hpx::id_type const first = make_test_target();
    hpx::id_type const second = make_test_target();
    reach_running(here, first);
    reach_running(here, second);

    // The events the agent got, with the target each came from.
    struct recorded
    {
        hpx::spinlock mtx;
        std::vector<lifecycle_event_notification> events;

        bool got(hpx::id_type const& target, event const ev)
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return std::ranges::any_of(
                events, [&](lifecycle_event_notification const& n) {
                    return n.actor == target && n.event == ev && n.epoch == 0;
                });
        }
    };
    auto const recorder = std::make_shared<recorded>();

    // One agent, registered for both targets through the low-level API,
    // which allows this (the high-level one creates an agent per call).
    hpx::id_type const agent = hpx::supervision::server::create_agent(
        [recorder](lifecycle_event_notification const& n) {
            std::scoped_lock<hpx::spinlock> l(recorder->mtx);
            recorder->events.push_back(n);
            return true;
        });
    auto const& manager = hpx::supervision::get_supervision_manager();
    manager.register_observer(first, agent);
    manager.register_observer(second, agent);
    HPX_TEST(wait_until([&] { return recorder->got(second, event::running); },
        arrival_timeout));

    // the first target ends
    HPX_TEST(
        hpx::supervision::publish_event(hpx::launch::sync, here, first,
            event::completed) == hpx::supervision::publish_result::applied);
    HPX_TEST(recorder->got(first, event::completed));

    // the second one, in the same epoch, is still reported
    HPX_TEST(hpx::supervision::publish_event(
                 hpx::launch::sync, here, second, event::losing_locality) ==
        hpx::supervision::publish_result::applied);
    HPX_TEST(wait_until(
        [&] { return recorder->got(second, event::losing_locality); },
        arrival_timeout));

    // the agent is the handle of both registrations
    manager.unregister_observer(agent);
}

// An observer registered while the callback of another one is still running
// gets the current state without waiting for that callback. A terminal event
// which that callback publishes synchronously then reaches the new observer as
// well, after the current state.
void test_terminal_from_callback_with_new_observer()
{
    hpx::id_type const here = hpx::find_here();
    hpx::id_type const target = make_test_target();
    reach_running(here, target);

    struct flags
    {
        std::atomic<bool> entered{false};
        std::atomic<bool> registered{false};
        std::atomic<bool> published{false};
    };
    auto const f = std::make_shared<flags>();

    hpx::id_type const publisher = hpx::supervision::register_observer(
        target, [f, target](lifecycle_event_notification const& n) {
            if (n.event == event::losing_locality)
            {
                f->entered.store(true, std::memory_order_release);
                wait_until([&] {
                    return f->registered.load(std::memory_order_acquire);
                });
                hpx::supervision::publish_event(target, event::completed, 0);
                f->published.store(true, std::memory_order_release);
            }
            return true;
        });

    auto const& manager = hpx::supervision::get_supervision_manager();
    HPX_TEST(manager.publish_event_tracked(target, event::losing_locality, 0)
                 .result == hpx::supervision::publish_result::applied);
    HPX_TEST(
        wait_until([&] { return f->entered.load(std::memory_order_acquire); }));

    // its first notification (losing_locality) doesn't wait for the callback
    auto const recorder = std::make_shared<event_recorder>();
    hpx::id_type const recorder_handle = hpx::supervision::register_observer(
        target, [recorder](lifecycle_event_notification const& n) {
            recorder->record(n);
            return true;
        });
    HPX_TEST(
        wait_until([&] { return recorder->got(event::losing_locality, 0); },
            arrival_timeout));
    HPX_TEST(!f->published.load(std::memory_order_acquire));
    f->registered.store(true, std::memory_order_release);

    HPX_TEST(
        wait_until([&] { return f->published.load(std::memory_order_acquire); },
            arrival_timeout));
    HPX_TEST(recorder->got(event::completed, 0));
    HPX_TEST_LT(recorder->find(event::losing_locality, 0),
        recorder->find(event::completed, 0));

    // the next epoch
    auto const next = manager.publish_event_tracked(target, event::started, 1);
    HPX_TEST(next.result == hpx::supervision::publish_result::applied);
    HPX_TEST(next.delivered.valid() &&
        next.delivered.wait_for(arrival_timeout) == hpx::future_status::ready);
    HPX_TEST(recorder->got(event::started, 1));

    hpx::supervision::unregister_observer(publisher);
    hpx::supervision::unregister_observer(recorder_handle);
}

// A fence overtakes what is still being delivered to an observer, also if its
// callback is stuck. What is published in the background after it, is delivered
// to that observer after the fence and after what it has overtaken. The other
// observers don't wait for the stuck one.
//
// The callback is stuck either in an event published in the background
// (losing_locality), or in the notification of the current state (running).
void test_fence_overtakes(event const stuck_on)
{
    hpx::id_type const here = hpx::find_here();
    hpx::id_type const target = make_test_target();
    reach_running(here, target);

    auto const stuck = std::make_shared<stuck_observer>();
    stuck->stuck_on = stuck_on;
    stuck->epoch = 0;
    auto const recorder = std::make_shared<event_recorder>();
    auto const [stuck_handle, recorder_handle] =
        register_observers(target, stuck, recorder);
    HPX_TEST(wait_until([&] { return recorder->got(event::running, 0); }));

    auto const& manager = hpx::supervision::get_supervision_manager();
    if (stuck_on == event::losing_locality)
    {
        HPX_TEST(manager.publish_event_tracked(target, stuck_on, 0).result ==
            hpx::supervision::publish_result::applied);
    }
    HPX_TEST(wait_until(
        [&] { return stuck->entered.load(std::memory_order_acquire); }));

    // the fence, not waited for
    auto const fence = manager.publish_event_tracked(
        target, event::failed, 0, hpx::throws, true);
    HPX_TEST(fence.result == hpx::supervision::publish_result::applied);
    HPX_TEST(fence.delivered.valid() &&
        fence.delivered.wait_for(arrival_timeout) == hpx::future_status::ready);
    HPX_TEST(stuck->received.got(event::failed, 0));
    HPX_TEST(recorder->got(event::failed, 0));

    // a new epoch waits for the stuck callback, but only for that observer
    auto const next = manager.publish_event_tracked(target, event::started, 1);
    HPX_TEST(next.result == hpx::supervision::publish_result::applied);
    HPX_TEST(wait_until(
        [&] { return recorder->got(event::started, 1); }, arrival_timeout));
    HPX_TEST(next.delivered.valid() && !next.delivered.is_ready());
    HPX_TEST(!stuck->received.got(event::started, 1));

    stuck->released.store(true, std::memory_order_release);
    HPX_TEST(next.delivered.valid() &&
        next.delivered.wait_for(arrival_timeout) == hpx::future_status::ready);
    HPX_TEST(stuck->received.got(event::started, 1));

    hpx::supervision::unregister_observer(stuck_handle);
    hpx::supervision::unregister_observer(recorder_handle);
}

int hpx_main()
{
    test_changing_heartbeat_is_delivered();
    test_no_event_after_terminal();
    test_new_epoch_after_old_terminal();
    test_terminal_latch_per_target();
    test_terminal_from_callback_with_new_observer();
    test_fence_overtakes(event::losing_locality);
    test_fence_overtakes(event::running);
    return hpx::local::finalize();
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
