//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Once hpx::supervision::finalize() has started on a locality, the locality is
// leaving: its supervision manager refuses new observers (per-target and
// activity observers) and its registry refuses new joins, all with
// hpx::error::service_unavailable, so that it starts no new deliveries that
// might have to wait for a locality dying meanwhile. Another locality trying
// to join it gets the same error from join(), and fan_out_join() just drops
// it. Both stay refused once finalize() returned, until init() accepts them
// again.
//
// Two more cases:
//   - an init() that fails after a finalize() refuses observers and joins
//     again when it rolls back, as nothing that serves them runs then;
//   - a join that a leaving peer refuses doesn't remove the record of the
//     peer the joining locality kept before (here a terminal one).
//
// Locality 0 drives the test, locality 1 only runs the actions below.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace {

    // short: the other locality may not have registered its registry yet,
    // discovery waits for it until this ran out
    constexpr std::chrono::milliseconds discovery_timeout{500};

    // the registry of locality 1, see init_here()
    hpx::supervision::registry& peer_registry()
    {
        static hpx::supervision::registry registry;
        return registry;
    }
}    // namespace

///////////////////////////////////////////////////////////////////////////////
// Actions run on locality 1

void init_here()
{
    peer_registry() =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
}
HPX_PLAIN_ACTION(init_here, init_here_action)

void finalize_here()
{
    hpx::supervision::finalize();
    peer_registry() = hpx::supervision::registry();
}
HPX_PLAIN_ACTION(finalize_here, finalize_here_action)

// Registers a per-target observer with the supervision manager on manager
// (for manager's own lifecycle), and unregisters it again if that worked.
// Returns the error the registration reported.
int register_observer_with(hpx::id_type const& manager)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::id_type const handle = hpx::supervision::register_observer(
        hpx::launch::sync, manager, manager,
        [](hpx::supervision::lifecycle_event_notification const&) {
            return true;
        },
        std::nullopt, ec);
    if (!ec)
    {
        hpx::supervision::unregister_observer(
            hpx::launch::sync, manager, handle);
    }
    return ec.value();
}
HPX_PLAIN_ACTION(register_observer_with, register_observer_with_action)

// The same for an activity observer.
int register_activity_observer_with(hpx::id_type const& manager)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::id_type const handle = hpx::supervision::register_activity_observer(
        hpx::launch::sync, manager,
        [](hpx::supervision::activity_notification const&) { return true; },
        std::nullopt, ec);
    if (!ec)
    {
        hpx::supervision::unregister_activity_observer(
            hpx::launch::sync, manager, handle);
    }
    return ec.value();
}
HPX_PLAIN_ACTION(
    register_activity_observer_with, register_activity_observer_with_action)

// Joins peer with the registry of this locality, returns the error reported.
int join_from_here(hpx::id_type const& peer)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    peer_registry().join(hpx::launch::sync, peer, ec);
    return ec.value();
}
HPX_PLAIN_ACTION(join_from_here, join_from_here_action)

// Joins peer through fan_out_join(), returns how many peers it joined.
std::size_t fan_out_join_from_here(hpx::id_type const& peer)
{
    std::vector<hpx::supervision::discovered_peer> const peers = {
        hpx::supervision::discovered_peer{
            .locality = peer, .registry_client = {}}};
    return hpx::supervision::fan_out_join(
        peer_registry(), peers, std::chrono::seconds(10))
        .size();
}
HPX_PLAIN_ACTION(fan_out_join_from_here, fan_out_join_from_here_action)

// Records a terminal state of target in the supervision manager of this
// locality, as an evicted peer leaves it behind. A no-op if target already
// reached a terminal state in a later epoch.
void record_terminal_state_of(hpx::id_type const& target)
{
    hpx::id_type const here = hpx::find_here();
    hpx::error_code ec(hpx::throwmode::lightweight);
    hpx::supervision::publish_event(hpx::launch::sync, here, target,
        hpx::supervision::event::started, 0, ec);
    hpx::supervision::publish_event(hpx::launch::sync, here, target,
        hpx::supervision::event::failed, 0, ec);
}
HPX_PLAIN_ACTION(record_terminal_state_of, record_terminal_state_of_action)

// The epoch of the terminal state of target the supervision manager of this
// locality keeps, no_terminal_state if it keeps none.
constexpr std::uint64_t no_terminal_state = static_cast<std::uint64_t>(-1);

std::uint64_t terminal_state_epoch_of(hpx::id_type const& target)
{
    hpx::error_code ec(hpx::throwmode::lightweight);
    auto const state = hpx::supervision::query_state(target, ec);
    return !ec && hpx::supervision::is_terminal(state.last_event) ?
        state.epoch :
        no_terminal_state;
}
HPX_PLAIN_ACTION(terminal_state_epoch_of, terminal_state_epoch_of_action)

///////////////////////////////////////////////////////////////////////////////
void test_finalize_refuses_observers(hpx::id_type const& peer)
{
    hpx::id_type const here = hpx::find_here();
    constexpr auto service_unavailable =
        static_cast<int>(hpx::error::service_unavailable);

    // The peer starts first: this locality isn't registered yet, so the peer
    // doesn't join it and its join() below has to contact this locality.
    init_here_action()(peer);

    hpx::supervision::registry local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);

    // an active locality accepts observers
    HPX_TEST_EQ(register_observer_with_action()(peer, here), 0);
    HPX_TEST_EQ(register_activity_observer_with_action()(peer, here), 0);

    bool hook_ran = false;
    hpx::supervision::testing::set_finalize_hook_for_testing([&] {
        hook_ran = true;

        // requests from other localities
        HPX_TEST_EQ(
            register_observer_with_action()(peer, here), service_unavailable);
        HPX_TEST_EQ(register_activity_observer_with_action()(peer, here),
            service_unavailable);

        // the registry of this locality joins nobody anymore
        hpx::error_code ec(hpx::throwmode::lightweight);
        local_registry.join(hpx::launch::sync, peer, ec);
        HPX_TEST_EQ(ec.value(), service_unavailable);

        // the peer can't join this locality, its fan_out_join() drops it
        // without reporting an error
        HPX_TEST_EQ(join_from_here_action()(peer, here), service_unavailable);
        HPX_TEST_EQ(
            fan_out_join_from_here_action()(peer, here), std::size_t(0));
    });

    hpx::supervision::finalize();
    hpx::supervision::testing::set_finalize_hook_for_testing({});
    HPX_TEST(hook_ran);

    // after finalize() returned, until the next init(), also for the registry
    // handle kept beyond finalize()
    HPX_TEST_EQ(
        register_observer_with_action()(peer, here), service_unavailable);
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        local_registry.join(hpx::launch::sync, peer, ec);
        HPX_TEST_EQ(ec.value(), service_unavailable);
    }

    // init() accepts observers again
    local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    HPX_TEST_EQ(register_observer_with_action()(peer, here), 0);
    HPX_TEST_EQ(register_activity_observer_with_action()(peer, here), 0);
    HPX_TEST_EQ(join_from_here_action()(peer, here), 0);

    hpx::supervision::finalize();
    finalize_here_action()(peer);
}

// An init() that fails after a finalize() leaves observers and joins refused.
void test_failed_init_keeps_refusing(hpx::id_type const& peer)
{
    hpx::id_type const here = hpx::find_here();
    constexpr auto service_unavailable =
        static_cast<int>(hpx::error::service_unavailable);

    init_here_action()(peer);
    hpx::supervision::registry local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    hpx::supervision::finalize();

    // this initialization fails after it accepted observers and joins again
    hpx::supervision::testing::set_init_hook_for_testing(
        [] { throw std::runtime_error("init fails for testing"); });
    bool init_failed = false;
    try
    {
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    }
    catch (std::runtime_error const&)
    {
        init_failed = true;
    }
    hpx::supervision::testing::set_init_hook_for_testing({});
    HPX_TEST(init_failed);
    HPX_TEST(!hpx::supervision::is_initialized());

    // refused as after the finalize()
    HPX_TEST_EQ(
        register_observer_with_action()(peer, here), service_unavailable);
    HPX_TEST_EQ(register_activity_observer_with_action()(peer, here),
        service_unavailable);
    HPX_TEST_EQ(join_from_here_action()(peer, here), service_unavailable);
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        local_registry.join(hpx::launch::sync, peer, ec);
        HPX_TEST_EQ(ec.value(), service_unavailable);
    }

    // the next init() that succeeds accepts them again
    local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);
    HPX_TEST_EQ(register_observer_with_action()(peer, here), 0);
    HPX_TEST_EQ(join_from_here_action()(peer, here), 0);

    hpx::supervision::finalize();
    finalize_here_action()(peer);
}

// A join refused by a leaving peer keeps what the joining locality recorded
// about the peer before.
void test_refused_join_keeps_terminal_state(hpx::id_type const& peer)
{
    hpx::id_type const here = hpx::find_here();
    constexpr auto service_unavailable =
        static_cast<int>(hpx::error::service_unavailable);

    init_here_action()(peer);
    hpx::supervision::registry const local_registry =
        hpx::supervision::init(hpx::launch::sync, discovery_timeout);

    // The peer keeps a terminal state of this locality, as one that evicted
    // it would. Its join below therefore seeds a new epoch.
    record_terminal_state_of_action()(peer, here);
    std::uint64_t const fenced_epoch =
        terminal_state_epoch_of_action()(peer, here);
    HPX_TEST_NEQ(fenced_epoch, no_terminal_state);

    bool hook_ran = false;
    hpx::supervision::testing::set_finalize_hook_for_testing([&] {
        hook_ran = true;

        // this locality is leaving and refuses the join, the peer keeps the
        // terminal state it had, in the same epoch: the refused join must not
        // move the fence on to the epoch it tried to start
        HPX_TEST_EQ(join_from_here_action()(peer, here), service_unavailable);
        HPX_TEST_EQ(terminal_state_epoch_of_action()(peer, here), fenced_epoch);
    });

    hpx::supervision::finalize();
    hpx::supervision::testing::set_finalize_hook_for_testing({});
    HPX_TEST(hook_ran);

    finalize_here_action()(peer);
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST_EQ(peers.size(), static_cast<std::size_t>(1));
    if (!peers.empty())
    {
        test_finalize_refuses_observers(peers.front());
        test_failed_init_keeps_refusing(peers.front());
        test_refused_join_keeps_terminal_state(peers.front());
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
