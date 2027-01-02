//  Copyright (c) 2026 Divyanshi Talreja
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/supervision_dispatch.hpp>

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/parcelset_base.hpp>
#endif

#include <cstdint>
#include <stdexcept>

namespace sup = hpx::supervision;

void configure_peer(bool refuse, std::uint64_t epoch)
{
    auto const here = hpx::find_here();
    sup::testing::set_register_observer_snapshot_hook({});
    sup::get_supervision_manager().refuse_new_observers(false);
    sup::remove_target(here);
    if (refuse)
    {
        // With no initial snapshot, these events reach the newly registered
        // lifecycle observer before the activity registration is refused.
        sup::testing::set_register_observer_snapshot_hook([here, epoch] {
            sup::publish_event(here, sup::event::started, epoch);
            sup::publish_event(here, sup::event::running, epoch);
            sup::get_supervision_manager().refuse_new_observers(true);
        });
    }
}
HPX_PLAIN_ACTION(configure_peer, configure_peer_action)

// Both joins observe the same tombstone. The second registry publishes the
// next epoch before the first join fails during registration.
void test_failed_join_keeps_epoch_of_other_join(hpx::id_type const& peer)
{
    constexpr std::uint64_t fenced_epoch = 5;
    sup::remove_target(peer);
    sup::publish_event_no_notify(peer, sup::event::started, fenced_epoch);
    sup::publish_event_no_notify(peer, sup::event::failed, fenced_epoch);

    sup::registry const first(hpx::find_here());
    sup::registry const second(hpx::find_here());
    sup::joined_peer second_join;
    sup::testing::set_join_hook_for_testing([&] {
        sup::testing::set_join_hook_for_testing({});
        second_join = second.join(hpx::launch::sync, peer);
        auto const state = sup::query_state(peer);
        HPX_TEST(state.last_event == sup::event::started);
        HPX_TEST_EQ(state.epoch, fenced_epoch + 1);
        throw std::runtime_error("the first join fails for the test");
    });

    auto failed = first.join(peer);
    failed.wait();
    sup::testing::set_join_hook_for_testing({});
    HPX_TEST(failed.has_exception());
    auto const state = sup::query_state(peer);
    HPX_TEST(state.last_event == sup::event::started);
    HPX_TEST_EQ(state.epoch, fenced_epoch + 1);
    second.leave(peer, second_join).get();
}

// The first join fails while a second is still registering against the
// mirrored epoch. Only two failures should leave a fence behind.
void test_overlapping_joins(hpx::id_type const& peer, bool second_fails)
{
    constexpr std::uint64_t epoch = 11;
    sup::remove_target(peer);
    sup::publish_event_no_notify(peer, sup::event::started, epoch - 1);
    sup::publish_event_no_notify(peer, sup::event::failed, epoch - 1);

    sup::registry const first(hpx::find_here());
    sup::registry const second(hpx::find_here());
    hpx::promise<void> mirrored;
    hpx::promise<void> release_first;
    auto entered = mirrored.get_future();
    auto release = release_first.get_future();
    sup::testing::set_join_hook_for_testing([&] {
        sup::publish_event_no_notify(peer, sup::event::started, epoch);
        sup::publish_event_no_notify(peer, sup::event::running, epoch);
        mirrored.set_value();
        release.get();
        throw std::runtime_error("first registration failed");
    });
    auto first_result = first.join(peer);
    entered.get();

    sup::testing::set_join_hook_for_testing([&] {
        release_first.set_value();
        first_result.wait();
        HPX_TEST(sup::query_state(peer).last_event == sup::event::running);
        if (second_fails)
        {
            throw std::runtime_error("second registration failed");
        }
    });
    auto second_result = second.join(peer);
    second_result.wait();
    sup::testing::set_join_hook_for_testing({});
    HPX_TEST(first_result.has_exception());
    HPX_TEST_EQ(second_result.has_exception(), second_fails);
    auto const state = sup::query_state(peer);
    HPX_TEST(state.last_event ==
        (second_fails ? sup::event::failed : sup::event::running));
    HPX_TEST_EQ(state.epoch, epoch);
    if (second_result.has_value())
    {
        second.leave(peer, second_result.get()).get();
    }
}

int hpx_main()
{
    auto const remotes = hpx::find_remote_localities();
    HPX_TEST_EQ(remotes.size(), 1U);
    if (remotes.empty())
        return hpx::finalize();

    auto const peer = remotes.front();
    sup::registry const registry(hpx::find_here());
    for (bool const tombstone : {false, true})
    {
        sup::remove_target(peer);
        if (tombstone)
        {
            sup::publish_event(peer, sup::event::started);
            sup::publish_event(peer, sup::event::failed);
        }
        constexpr std::uint64_t mirrored_epoch = 7;
        hpx::async<configure_peer_action>(peer, true, mirrored_epoch).get();
        hpx::error_code ec(hpx::throwmode::lightweight);
        registry.join(hpx::launch::sync, peer, ec);
        HPX_TEST(hpx::get_error(ec) == hpx::error::service_unavailable);
        HPX_TEST(registry.snapshot_peers(hpx::launch::sync).empty());
        auto const state = sup::query_state(peer);
        if (tombstone)
        {
            HPX_TEST(sup::is_terminal(state.last_event));
            HPX_TEST_EQ(state.epoch, mirrored_epoch);
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
            hpx::parcelset::detail::locality_rejoined(
                hpx::naming::get_locality_id_from_id(peer), mirrored_epoch + 1);
#endif
        }
        else
        {
            HPX_TEST(state.last_event == sup::event::unknown);
        }
        hpx::async<configure_peer_action>(peer, false, 0).get();
    }
    test_failed_join_keeps_epoch_of_other_join(peer);
    test_overlapping_joins(peer, false);
    test_overlapping_joins(peer, true);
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
