//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The supervision state a locality keeps for a joined peer is shared by all
// registries on that locality that joined the peer, including the registry
// of a later init() cycle while the joins of the previous one are still
// being left. A registry that is done with the peer must not undo the state
// another registry's join relies on:
//   - a leave of one registry keeps the state while another registry still
//     holds a join of the peer (e.g. the deferred leave finalize() schedules
//     for an automatic join that completes only after the next cycle joined
//     the peer);
//   - a failed join of one registry neither removes the state another
//     registry's join seeded meanwhile, nor fences the epoch that join
//     started over a tombstone.
//
// Locality 0 runs the test, its registries join locality 1. Where a mirrored
// lifecycle notification could rebuild a state a registry removed by mistake,
// the notifications locality 1 sends are held until the checks are done.
// That test runs first: an event published on locality 1 is delivered to
// every observer still registered there, also to those of registries that
// left already (their observers are unregistered without waiting), and the
// publication waits for the delivery, which the hold would delay.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {

    // Holds every lifecycle notification a registry of this locality receives
    // until release() is called or this goes out of scope. Bounded, so that a
    // notification something waits for cannot hold the test forever; a hold
    // that ends before the release fails the test (see timed_out()). The hook
    // may run after this is gone, so the state it uses is shared with it.
    struct hold_notifications
    {
        hold_notifications()
        {
            hpx::supervision::testing::set_lifecycle_observer_hook_for_testing(
                [released = released_f, timed_out = timed_out_flag] {
                    if (released.wait_for(std::chrono::seconds(10)) !=
                        hpx::future_status::ready)
                    {
                        timed_out->store(true);
                    }
                });
        }

        hold_notifications(hold_notifications const&) = delete;
        hold_notifications& operator=(hold_notifications const&) = delete;

        ~hold_notifications()
        {
            release();
        }

        void release()
        {
            if (!release_done)
            {
                release_done = true;
                hpx::supervision::testing::
                    set_lifecycle_observer_hook_for_testing({});
                released.set_value();
            }
        }

        bool timed_out() const
        {
            return timed_out_flag->load();
        }

        hpx::promise<void> released;
        hpx::shared_future<void> released_f = released.get_future().share();
        std::shared_ptr<std::atomic<bool>> timed_out_flag =
            std::make_shared<std::atomic<bool>>(false);
        bool release_done = false;
    };

    // Holds the first registry::join() that reads the peer's state (see
    // hpx::supervision::testing::set_join_hook_for_testing()) until release()
    // is called. If `fail` is set, that join fails once released, before it
    // registers its observers, as a join whose registration fails does.
    struct hold_first_join
    {
        explicit hold_first_join(bool fail)
        {
            hpx::supervision::testing::set_join_hook_for_testing([this, fail] {
                if (!held.exchange(true))
                {
                    announced.set_value();
                    released_f.wait();
                    if (fail)
                    {
                        throw std::runtime_error("the join failed");
                    }
                }
            });
        }

        hold_first_join(hold_first_join const&) = delete;
        hold_first_join& operator=(hold_first_join const&) = delete;

        ~hold_first_join()
        {
            release();
        }

        void wait_until_held()
        {
            if (announced_f.wait_for(std::chrono::seconds(10)) !=
                hpx::future_status::ready)
                throw std::runtime_error("join did not reach the test hook");
        }

        void release()
        {
            if (!release_done)
            {
                release_done = true;
                hpx::supervision::testing::set_join_hook_for_testing({});
                released.set_value();
            }
        }

        std::atomic<bool> held{false};
        hpx::promise<void> announced;
        hpx::future<void> announced_f = announced.get_future();
        hpx::promise<void> released;
        hpx::shared_future<void> released_f = released.get_future().share();
        bool release_done = false;
    };

    // the state this locality keeps for peer
    hpx::supervision::lifecycle_state state_of(hpx::id_type const& peer)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        return hpx::supervision::query_state(peer, ec);
    }

    // starts a test with no state kept for peer
    void forget(hpx::id_type const& peer)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::supervision::remove_target(peer, ec);
        HPX_TEST(state_of(peer).last_event == hpx::supervision::event::unknown);
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// The join of r1 reads the peer's state first, but completes only after r2
// joined the peer as well; leaving it keeps the state, which r2's join
// relies on. Leaving r2 as well removes it.
//
// The notifications are not held here: r1's join publishes event::started on
// the peer, which waits until r2's observer got the notification of the
// peer's state, so none is left for r2 once r1's join completed, and those
// for r1 are no longer mirrored once r1 left.
void test_leave_keeps_state_held_by_other_join(hpx::id_type const& peer)
{
    using hpx::supervision::event;

    forget(peer);

    hpx::supervision::registry const r1(hpx::find_here());
    hpx::supervision::registry const r2(hpx::find_here());

    hold_first_join holding(false);
    hpx::future<hpx::supervision::joined_peer> f1 = r1.join(peer);
    holding.wait_until_held();

    hpx::supervision::joined_peer const j2 = r2.join(hpx::launch::sync, peer);
    HPX_TEST(state_of(peer).last_event == event::started);

    holding.release();
    hpx::supervision::joined_peer const j1 = f1.get();

    r1.leave(peer, j1).get();
    HPX_TEST(state_of(peer).last_event == event::started);

    r2.leave(peer, j2).get();
    HPX_TEST(state_of(peer).last_event == event::unknown);
}

// The join of r1 reads the peer's state (there is none) first, and fails
// only after r2 joined the peer and seeded it; the state stays.
void test_failed_join_keeps_state_of_other_join(hpx::id_type const& peer)
{
    using hpx::supervision::event;

    forget(peer);

    hold_notifications notifications;
    hpx::supervision::registry const r1(hpx::find_here());
    hpx::supervision::registry const r2(hpx::find_here());

    hold_first_join failing(true);
    hpx::future<hpx::supervision::joined_peer> f1 = r1.join(peer);
    failing.wait_until_held();

    hpx::supervision::joined_peer const j2 = r2.join(hpx::launch::sync, peer);
    auto const seeded = state_of(peer);
    HPX_TEST(seeded.last_event == event::started);

    failing.release();
    f1.wait();
    HPX_TEST(f1.has_exception());

    auto const state = state_of(peer);
    HPX_TEST(state.last_event == event::started);
    HPX_TEST_EQ(state.epoch, seeded.epoch);

    HPX_TEST(!notifications.timed_out());
    notifications.release();

    r2.leave(peer, j2).get();
}

// The same over a tombstone: both joins read the terminal state of an epoch,
// r2 starts the next epoch, and the failed join of r1 doesn't fence it.
//
// The notifications are not held here: a fence of r2's epoch latches, no
// mirrored notification can undo it.
void test_failed_join_keeps_epoch_of_other_join(hpx::id_type const& peer)
{
    using hpx::supervision::event;

    forget(peer);

    // the tombstone of an earlier, fenced lifecycle of the peer
    constexpr std::uint64_t fenced_epoch = 5;
    hpx::supervision::publish_event_no_notify(
        peer, event::started, fenced_epoch);
    hpx::supervision::publish_event_no_notify(
        peer, event::failed, fenced_epoch);

    hpx::supervision::registry const r1(hpx::find_here());
    hpx::supervision::registry const r2(hpx::find_here());

    hold_first_join failing(true);
    hpx::future<hpx::supervision::joined_peer> f1 = r1.join(peer);
    failing.wait_until_held();

    hpx::supervision::joined_peer const j2 = r2.join(hpx::launch::sync, peer);
    auto const seeded = state_of(peer);
    HPX_TEST(seeded.last_event == event::started);
    HPX_TEST_EQ(seeded.epoch, fenced_epoch + 1);

    failing.release();
    f1.wait();
    HPX_TEST(f1.has_exception());

    auto const state = state_of(peer);
    HPX_TEST(state.last_event == event::started);
    HPX_TEST_EQ(state.epoch, fenced_epoch + 1);

    r2.leave(peer, j2).get();
}

void test_self_join_seed_rollback()
{
    using hpx::supervision::event;
    auto const here = hpx::find_here();
    auto& manager = hpx::supervision::get_supervision_manager();
    std::uint64_t reservation = 0;
    forget(here);
    auto check_mirrored_seed = [&] {
        manager.acquire_registry_target(here, reservation);
        hpx::error_code ec;
        auto const seed = manager.publish_registry_event(
            here, event::started, 0, reservation, ec);
        HPX_TEST(!ec);
        HPX_TEST(seed == hpx::supervision::publish_result::applied);
        manager.release_registry_target(here, reservation, true);
        HPX_TEST(state_of(here).last_event == event::unknown);
    };
    check_mirrored_seed();

    // Registering an observer alone does not supply a lifecycle state.
    // Rolling back the last reservation unregisters the observer.
    [[maybe_unused]] auto observer = hpx::supervision::register_observer(
        hpx::launch::sync, here, here, [](auto const&) { return true; });
    check_mirrored_seed();

    manager.acquire_registry_target(here, reservation);
    manager.publish_event(here, event::started, 0);
    manager.release_registry_target(here, reservation, true);
    HPX_TEST(state_of(here).last_event == event::started);
    forget(here);
}

// An explicit remove forgets the shadow without unsubscribing a registry.
void test_mirror_after_remove(hpx::id_type const& peer)
{
    using hpx::supervision::event;
    auto& manager = hpx::supervision::get_supervision_manager();
    std::uint64_t reservation = 0;
    manager.acquire_registry_target(peer, reservation);
    manager.publish_event(peer, event::started, 3);
    manager.commit_registry_target(peer, reservation, 3);
    forget(peer);
    hpx::error_code ec;
    auto const result = manager.publish_event_tracked(
        peer, event::started, 4, ec, false, reservation);
    HPX_TEST(!ec);
    HPX_TEST(result.result == hpx::supervision::publish_result::applied);
    HPX_TEST_EQ(state_of(peer).epoch, std::uint64_t{4});
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    auto const locality = hpx::naming::get_locality_id_from_id(peer);
    auto const before = hpx::parcelset::detail::locality_generation(locality);
    forget(peer);
    manager.publish_event_tracked(
        peer, event::started, 4, ec, false, reservation);
    HPX_TEST(!ec);
    auto const stale = manager.publish_event_tracked(
        peer, event::failed, 4, ec, true, 0, before);
    HPX_TEST(!ec);
    HPX_TEST(stale.result == hpx::supervision::publish_result::stale_epoch);
    HPX_TEST(state_of(peer).last_event == event::started);
#endif
    manager.release_registry_target(peer, reservation, false);
}

// Run on the observed locality. The observers live together on the other
// locality, so the second callback also exercises per-locality delivery order.
void release_with_pending_fence(std::uint64_t epoch)
{
    using hpx::supervision::event;
    auto const here = hpx::find_here();
    auto& manager = hpx::supervision::get_supervision_manager();
    std::uint64_t reservation = 0;
    manager.acquire_registry_target(here, reservation);
    manager.publish_event(here, event::started, epoch);
    manager.acquire_registry_target(here, reservation);
    HPX_TEST(!manager.fail_exclusive_registry_target(here, reservation, epoch));
    manager.release_registry_target(here, reservation, true);
    manager.release_registry_target(here, reservation, false);
}

HPX_PLAIN_ACTION(release_with_pending_fence, release_with_pending_fence_action)

void test_deferred_fence_delivery(hpx::id_type const& peer)
{
    using hpx::supervision::event;
    using namespace std::chrono_literals;
    constexpr std::uint64_t epoch = 40;

    struct observations
    {
        hpx::promise<void> entered, release, finished;
        std::atomic<unsigned> stage{0};
    };
    auto state = std::make_shared<observations>();
    auto entered = state->entered.get_future();
    auto release = state->release.get_future().share();
    auto finished = state->finished.get_future();
    [[maybe_unused]] auto first = hpx::supervision::register_observer(
        hpx::launch::sync, peer, peer,
        [state, release, peer](auto const& notification) {
            if (notification.epoch == epoch &&
                notification.event == event::failed)
            {
                state->entered.set_value();
                HPX_TEST(release.wait_for(30s) == hpx::future_status::ready);
                auto next = hpx::supervision::publish_event(
                    peer, peer, event::started, epoch + 1);
                if (next.wait_for(10s) == hpx::future_status::ready)
                    HPX_TEST(next.get() ==
                        hpx::supervision::publish_result::applied);
                else
                    HPX_TEST_MSG(false,
                        "reentrant publication waited for its own callback");
                HPX_TEST_EQ(state->stage.fetch_add(1), 0U);
                return false;
            }
            HPX_TEST(notification.epoch != epoch + 1);
            return true;
        });
    auto second = hpx::supervision::register_observer(
        hpx::launch::sync, peer, peer, [state](auto const& notification) {
            if (notification.epoch == epoch &&
                notification.event == event::failed)
                HPX_TEST_EQ(state->stage.fetch_add(1), 1U);
            if (notification.epoch == epoch + 1)
            {
                HPX_TEST_EQ(state->stage.load(), 2U);
                state->finished.set_value();
            }
            return true;
        });
    auto left = hpx::async<release_with_pending_fence_action>(peer, epoch);
    HPX_TEST(entered.wait_for(10s) == hpx::future_status::ready);
    HPX_TEST(left.wait_for(5s) == hpx::future_status::ready);
    state->release.set_value();
    left.get();
    HPX_TEST(finished.wait_for(10s) == hpx::future_status::ready);
    hpx::supervision::unregister_observer(hpx::launch::sync, peer, second);
}

void test_removed_join_reservation(hpx::id_type const& peer)
{
    forget(peer);
    hpx::supervision::registry const registry(hpx::find_here());
    hold_first_join holding(false);
    auto joining = registry.join(peer);
    holding.wait_until_held();
    forget(peer);
    holding.release();
    hpx::error_code ec(hpx::throwmode::lightweight);
    joining.get(ec);
    HPX_TEST_EQ(hpx::get_error(ec), hpx::error::invalid_status);
    HPX_TEST(registry.snapshot_peers().get().empty());

    auto replacement = registry.join(hpx::launch::sync, peer);
    registry.leave(peer, replacement).get();
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        // first, see the comment at the top
        test_failed_join_keeps_state_of_other_join(peers.front());
        test_leave_keeps_state_held_by_other_join(peers.front());
        test_failed_join_keeps_epoch_of_other_join(peers.front());
        test_self_join_seed_rollback();
        test_mirror_after_remove(peers.front());
        test_removed_join_reservation(peers.front());
        test_deferred_fence_delivery(peers.front());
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
