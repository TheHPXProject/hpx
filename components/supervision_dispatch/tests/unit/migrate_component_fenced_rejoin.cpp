//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks what a fence means for migrations, and that only a new
// epoch salvages a fenced locality.
//
// Once failure detection has fenced a locality, it is recorded as lost
// (parcelset::detail::locality_lost): AGAS doesn't commit a migration to it,
// and doesn't begin a migration it asks for. A migration that AGAS didn't
// begin has to fail, and leave the object usable where it is (it mustn't
// stay marked as migrated). Once the locality joins again in a new epoch of
// its lifecycle, it isn't lost anymore, and migrations to and from it work
// again.
//
// The test runs on two localities, both alive. The console stands in for
// failure detection: it publishes the events a fence publishes for the other
// locality, and records it as lost, as the fence does
// (fence_unresponsive_peer in dispatch_api.cpp). It then publishes the start
// of a new epoch for it, as a join after the fence does. Both objects are
// created on the console, so the console manages their ids, and its record is
// the one that counts for their migrations. (The id of an object created on
// the peer would be managed by the peer, which doesn't consider itself lost.)

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/async_distributed.hpp>
#include <hpx/modules/components.hpp>
#include <hpx/modules/components_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/serialization.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <cstdint>
#include <vector>

#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)

///////////////////////////////////////////////////////////////////////////////
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;

    explicit test_server(int const data)
      : data_(data)
    {
    }

    test_server(test_server const&) = delete;
    test_server& operator=(test_server const&) = delete;

    test_server(test_server&& rhs) noexcept
      : base_type(static_cast<base_type&&>(rhs))
      , data_(rhs.data_)
    {
    }

    test_server& operator=(test_server&&) = delete;

    ~test_server() = default;

    // the locality the object lives on
    [[nodiscard]] std::uint32_t call() const
    {
        return hpx::get_locality_id();
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & data_;
        // clang-format on
    }

private:
    int data_ = 0;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using call_action = test_server::call_action;
HPX_REGISTER_ACTION_DECLARATION(call_action)
HPX_REGISTER_ACTION(call_action)

///////////////////////////////////////////////////////////////////////////////
// Returns the error a migration failed with, hpx::error::success if it
// succeeded.
hpx::error migration_error(
    hpx::id_type const& object, hpx::id_type const& target)
{
    try
    {
        HPX_TEST(hpx::components::migrate<test_server>(object, target).get() ==
            object);
    }
    catch (hpx::exception const& e)
    {
        return e.get_error();
    }
    return hpx::error::success;
}

void test_fenced_rejoin(hpx::id_type const& peer)
{
    hpx::id_type const here = hpx::find_here();
    std::uint32_t const here_id = hpx::get_locality_id();
    std::uint32_t const peer_id = hpx::naming::get_locality_id_from_id(peer);

    // One object lives here, one on the peer, both are managed here: the
    // second one is created here and migrated to the peer.
    hpx::id_type const local_object =
        hpx::new_<test_server>(here, 1).get();    // NOLINT
    hpx::id_type const remote_object =
        hpx::new_<test_server>(here, 2).get();    // NOLINT
    HPX_TEST_EQ(migration_error(remote_object, peer), hpx::error::success);
    HPX_TEST_EQ(call_action()(local_object), here_id);
    HPX_TEST_EQ(call_action()(remote_object), peer_id);

    // The peer's lifecycle as this locality sees it: an epoch has started,
    // and the fence ends it with event::failed.
    std::uint64_t const epoch = hpx::supervision::query_state(peer).epoch + 1;
    HPX_TEST(
        hpx::supervision::publish_event(peer, hpx::supervision::event::started,
            epoch) == hpx::supervision::publish_result::applied);
    HPX_TEST(
        hpx::supervision::publish_event(peer, hpx::supervision::event::failed,
            epoch) == hpx::supervision::publish_result::applied);

    // the fence records the peer as lost (see fence_unresponsive_peer)
    HPX_TEST(hpx::parcelset::detail::locality_lost(peer_id, epoch));
    HPX_TEST(hpx::parcelset::detail::was_locality_lost(peer_id));

    // AGAS doesn't commit a migration to the fenced peer: the object stays
    // here
    HPX_TEST_EQ(migration_error(local_object, peer),
        hpx::error::locality_was_disconnected);
    HPX_TEST_EQ(call_action()(local_object), here_id);

    // AGAS doesn't begin a migration the fenced peer asks for: the migration
    // fails, and the object is still usable on the peer (it isn't marked as
    // migrated, which would make it refuse all requests)
    HPX_TEST_EQ(migration_error(remote_object, here),
        hpx::error::locality_was_disconnected);
    HPX_TEST_EQ(call_action()(remote_object), peer_id);

    // An event within the fenced epoch doesn't salvage the peer (it is a
    // terminal one, and absorbed).
    HPX_TEST(
        hpx::supervision::publish_event(peer, hpx::supervision::event::failed,
            epoch) == hpx::supervision::publish_result::already_terminal);
    HPX_TEST(hpx::parcelset::detail::was_locality_lost(peer_id));

    // The peer joins again, in a new epoch: it isn't lost anymore.
    HPX_TEST(
        hpx::supervision::publish_event(peer, hpx::supervision::event::started,
            epoch + 1) == hpx::supervision::publish_result::applied);
    HPX_TEST(!hpx::parcelset::detail::was_locality_lost(peer_id));

    // A fence of the old epoch that checked the state before the peer joined
    // again, and records the loss only now, is ignored.
    HPX_TEST(!hpx::parcelset::detail::locality_lost(peer_id, epoch));
    HPX_TEST(!hpx::parcelset::detail::was_locality_lost(peer_id));

    // migrations to and from the peer work again
    HPX_TEST_EQ(migration_error(local_object, peer), hpx::error::success);
    HPX_TEST_EQ(call_action()(local_object), peer_id);

    HPX_TEST_EQ(migration_error(remote_object, here), hpx::error::success);
    HPX_TEST_EQ(call_action()(remote_object), here_id);
}

int hpx_main()
{
    std::vector<hpx::id_type> const peers = hpx::find_remote_localities();
    HPX_TEST(!peers.empty());
    if (!peers.empty())
    {
        test_fenced_rejoin(peers.front());
    }

    return hpx::finalize();
}

#else

int hpx_main()
{
    // nothing is recorded for a fence without hpx::force_disconnect
    return hpx::finalize();
}

#endif

int main(int argc, char* argv[])
{
    HPX_TEST_EQ_MSG(
        hpx::init(argc, argv), 0, "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
