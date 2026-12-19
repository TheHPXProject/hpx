//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// register_observer() doesn't wait for the notification of the target's
// current state, nor for the activity_transition::first_observer notification
// that waits for it. The callbacks invoked for those may still remove the
// target or unregister its observer, as they could when registration delivered
// them synchronously: the activity notifications this reserves are delivered
// after the one being delivered, without waiting for it (which would never
// end). Also, a failure of the notification of the current state that is
// reported only after the target moved on to a new epoch must not mark the new
// epoch as failed.

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/supervision.hpp>

#include "supervision_test_helpers.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace {

    // generous, for loaded CI machines: without the fix the waits below
    // never end
    constexpr std::chrono::seconds delivery_timeout{30};

    // Records the activity notifications for one target.
    struct activity_recorder
    {
        hpx::id_type target;
        mutable hpx::spinlock mtx;
        std::vector<hpx::supervision::activity_transition> transitions;

        explicit activity_recorder(hpx::id_type t)
          : target(HPX_MOVE(t))
        {
        }

        void record(hpx::supervision::activity_notification const& n)
        {
            if (n.actor == target)
            {
                std::scoped_lock<hpx::spinlock> l(mtx);
                transitions.push_back(n.transition);
            }
        }

        std::vector<hpx::supervision::activity_transition> get() const
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            return transitions;
        }

        void reset()
        {
            std::scoped_lock<hpx::spinlock> l(mtx);
            transitions.clear();
        }

        // waits until n notifications were recorded
        bool wait_for(std::size_t const n) const
        {
            return wait_until(
                [&] { return get().size() >= n; }, delivery_timeout);
        }
    };

    using hpx::supervision::activity_transition;

    // what the activity observers get for a target that gets its first
    // observer, which is gone again soon after
    std::vector<activity_transition> activated_and_deactivated()
    {
        return {activity_transition::first_observer,
            activity_transition::last_observer_unregistered};
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// The first observer of a target that has a state returns false from the
// callback for the notification of that state: it is unregistered, and the
// activity observers get first_observer and then last_observer_unregistered.
// Removing the observer used to wait for the first_observer notification,
// which waits for the callback to have returned.
void test_initial_callback_unregisters(hpx::id_type const& locality)
{
    hpx::id_type const target = make_test_target();
    hpx::supervision::publish_event(
        hpx::launch::sync, locality, target, hpx::supervision::event::started);

    activity_recorder recorder(target);
    hpx::id_type const activity_handle =
        hpx::supervision::register_activity_observer(hpx::launch::sync,
            locality, [&](hpx::supervision::activity_notification const& n) {
                recorder.record(n);
                return true;
            });

    // the replay of target's state (already_active) isn't tested here
    HPX_TEST(recorder.wait_for(1));
    recorder.reset();

    // relaxed: the recorder's lock orders the increment before the check,
    // the callback returns (and unregisters) only after it
    //
    // The callback shares the counter: if the wait below times out, the
    // notification may still be on its way when this function returns, and
    // nothing below waits for the lifecycle callback (remove_target() doesn't
    // either). The callback then still has a valid counter to count in.
    auto const invocations = std::make_shared<std::atomic<int>>(0);
    [[maybe_unused]] hpx::id_type const handle =
        hpx::supervision::register_observer(hpx::launch::sync, locality, target,
            [invocations](
                hpx::supervision::lifecycle_event_notification const&) {
                invocations->fetch_add(1, std::memory_order_relaxed);
                return false;    // unregister
            });

    HPX_TEST(recorder.wait_for(2));
    HPX_TEST(recorder.get() == activated_and_deactivated());
    HPX_TEST_EQ(invocations->load(std::memory_order_relaxed), 1);

    hpx::supervision::unregister_activity_observer(
        hpx::launch::sync, locality, activity_handle);
    hpx::supervision::remove_target(hpx::launch::sync, locality, target);
}

///////////////////////////////////////////////////////////////////////////////
// An activity observer removes the target from its callback for the
// first_observer notification of the target.
void test_activity_callback_removes_target(hpx::id_type const& locality)
{
    hpx::id_type const target = make_test_target();

    activity_recorder recorder(target);
    // relaxed: set before the notification is recorded, the recorder's
    // lock orders it before the check below
    std::atomic<bool> removed(false);
    hpx::id_type const activity_handle =
        hpx::supervision::register_activity_observer(hpx::launch::sync,
            locality, [&](hpx::supervision::activity_notification const& n) {
                if (n.actor == target &&
                    n.transition == activity_transition::first_observer)
                {
                    hpx::supervision::remove_target(
                        hpx::launch::sync, locality, target);
                    removed.store(true, std::memory_order_relaxed);
                }
                recorder.record(n);
                return true;
            });

    // the observer is gone with the target
    [[maybe_unused]] hpx::id_type const handle =
        hpx::supervision::register_observer(hpx::launch::sync, locality, target,
            [](hpx::supervision::lifecycle_event_notification const&) {
                return true;
            });

    HPX_TEST(recorder.wait_for(2));
    HPX_TEST(removed.load(std::memory_order_relaxed));
    HPX_TEST(recorder.get() == activated_and_deactivated());

    hpx::supervision::unregister_activity_observer(
        hpx::launch::sync, locality, activity_handle);
}

///////////////////////////////////////////////////////////////////////////////
// An activity observer unregisters the target's only lifecycle observer from
// its callback for the first_observer notification of the target.
void test_activity_callback_unregisters_observer(hpx::id_type const& locality)
{
    hpx::id_type const target = make_test_target();

    // The callback may run before register_observer() below returned the
    // handle to unregister.
    hpx::promise<hpx::id_type> handle_promise;
    hpx::shared_future<hpx::id_type> const handle =
        handle_promise.get_future().share();

    activity_recorder recorder(target);
    // relaxed, as removed in test_activity_callback_removes_target()
    std::atomic<bool> unregistered(false);
    hpx::id_type const activity_handle =
        hpx::supervision::register_activity_observer(hpx::launch::sync,
            locality, [&](hpx::supervision::activity_notification const& n) {
                if (n.actor == target &&
                    n.transition == activity_transition::first_observer)
                {
                    hpx::supervision::unregister_observer(
                        hpx::launch::sync, locality, handle.get());
                    unregistered.store(true, std::memory_order_relaxed);
                }
                recorder.record(n);
                return true;
            });

    handle_promise.set_value(
        hpx::supervision::register_observer(hpx::launch::sync, locality, target,
            [](hpx::supervision::lifecycle_event_notification const&) {
                return true;
            }));

    HPX_TEST(recorder.wait_for(2));
    HPX_TEST(unregistered.load(std::memory_order_relaxed));
    HPX_TEST(recorder.get() == activated_and_deactivated());

    hpx::supervision::unregister_activity_observer(
        hpx::launch::sync, locality, activity_handle);
    hpx::supervision::remove_target(hpx::launch::sync, locality, target);
}

///////////////////////////////////////////////////////////////////////////////
// The callback for the notification of the target's current state (epoch 1,
// sequence number 1) fails only after the target started a new epoch (epoch 2,
// sequence number 1 again). The failure belongs to the old epoch, the new one
// stays healthy. publish_event_no_notify() is local only.
void test_late_initial_failure_keeps_new_epoch()
{
    hpx::id_type const target = make_test_target();
    hpx::supervision::publish_event(
        target, hpx::supervision::event::started, 1);

    // The first_observer notification is delivered once the notification of
    // the current state was delivered, and its failure was recorded.
    activity_recorder recorder(target);
    hpx::id_type const activity_handle =
        hpx::supervision::register_activity_observer(
            [&](hpx::supervision::activity_notification const& n) {
                recorder.record(n);
                return true;
            });
    HPX_TEST(recorder.wait_for(1));    // already_active
    recorder.reset();

    // flags that publish no other data
    std::atomic<bool> entered(false);
    std::atomic<bool> release(false);
    hpx::id_type const handle = hpx::supervision::register_observer(target,
        [&](hpx::supervision::lifecycle_event_notification const&) -> bool {
            entered.store(true, std::memory_order_relaxed);
            while (!release.load(std::memory_order_relaxed))
            {
                hpx::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            throw std::runtime_error("observer failed");
        });

    HPX_TEST(wait_until([&] { return entered.load(std::memory_order_relaxed); },
        delivery_timeout));

    // the target restarts while the notification is still being delivered
    HPX_TEST(hpx::supervision::publish_event_no_notify(target,
                 hpx::supervision::event::started,
                 2) == hpx::supervision::publish_result::applied);

    release.store(true, std::memory_order_relaxed);
    HPX_TEST(recorder.wait_for(1));    // first_observer

    hpx::supervision::lifecycle_state const state =
        hpx::supervision::query_state(target);
    HPX_TEST_EQ(state.epoch, static_cast<std::uint64_t>(2));
    HPX_TEST(state.last_event == hpx::supervision::event::started);

    hpx::supervision::unregister_observer(handle);
    hpx::supervision::unregister_activity_observer(activity_handle);
    hpx::supervision::remove_target(target);
}

int hpx_main()
{
    for (auto const& locality : hpx::find_all_localities())
    {
        HPX_SUPERVISION_TEST_RUN(test_initial_callback_unregisters, locality);
        HPX_SUPERVISION_TEST_RUN(
            test_activity_callback_removes_target, locality);
        HPX_SUPERVISION_TEST_RUN(
            test_activity_callback_unregisters_observer, locality);
    }

    HPX_SUPERVISION_TEST_RUN(test_late_initial_failure_keeps_new_epoch);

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
