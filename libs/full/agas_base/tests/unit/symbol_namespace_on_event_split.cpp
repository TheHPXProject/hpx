//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that subscribing to a name (on_symbol_namespace_event) whose symbol
// namespace is local does not block while the credit of the stored gid is
// being split.
//
// If the gid stored for a name has run out of credits, handing out a copy of
// it requires requesting new credits from the gid's owner (an incref round
// trip). The symbol namespace used to wait for this round trip while handling
// the subscription. As the client side invokes the symbol namespace inline if
// it is local, the subscriber blocked until the (possibly remote and slow)
// owner of the gid had answered.
//
// The test stores a gid owned by locality 1 in the symbol namespace of
// locality 0, exhausts its credits, blocks the only worker thread of
// locality 1 (so it cannot answer the incref request for a while), and
// subscribes to the name on locality 0. The subscription is expected to
// return right away, its future becomes ready once locality 1 has answered.
// The same holds for registering an id with exhausted credits: the blocking
// register_name returns once the AGAS RPC timeout has expired, and the
// registration completes once locality 1 has answered.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_init.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/async.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/agas_base.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming.hpp>
#include <hpx/modules/testing.hpp>
#include <hpx/modules/timing.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// Block the (only) worker thread of the locality this is executed on, without
// yielding to the HPX scheduler. While this runs, the locality can't execute
// any other HPX thread, in particular it can't handle incref requests.
void block_worker_thread(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}
HPX_PLAIN_ACTION(block_worker_thread)

///////////////////////////////////////////////////////////////////////////////
// A trivial component, used only to obtain a credit-managed gid owned by a
// remote locality.
struct test_server : hpx::components::component_base<test_server>
{
};

using test_server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(test_server_type, test_server)

///////////////////////////////////////////////////////////////////////////////
constexpr int block_duration_ms = 5000;

bool same_object(hpx::id_type const& lhs, hpx::id_type const& rhs)
{
    return hpx::naming::detail::get_stripped_gid(lhs.get_gid()) ==
        hpx::naming::detail::get_stripped_gid(rhs.get_gid());
}

///////////////////////////////////////////////////////////////////////////////
// A subscription to a name that is already bound to a gid that still has
// enough credits is satisfied right away.
void test_on_event_fast_path(hpx::id_type const& remote)
{
    // the '/0/' prefix places the name into the symbol namespace of
    // locality 0, i.e. the subscription below is handled locally
    std::string const name = "/0/symbol_namespace_on_event_split/fast";

    hpx::id_type const id = hpx::new_<test_server>(remote).get();
    HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, id));

    hpx::future<hpx::id_type> f =
        hpx::agas::on_symbol_namespace_event(name, true);

    hpx::id_type const result = f.get();
    HPX_TEST(same_object(result, id));
    HPX_TEST(hpx::naming::detail::has_credits(result.get_gid()));

    HPX_TEST(
        hpx::agas::unregister_name(hpx::launch::sync, name) != hpx::invalid_id);
}

///////////////////////////////////////////////////////////////////////////////
// A subscription to a name that is not bound yet is satisfied as soon as the
// name is bound (this exercises the notification from bind).
void test_on_event_before_bind(hpx::id_type const& remote)
{
    std::string const name = "/0/symbol_namespace_on_event_split/later";

    hpx::future<hpx::id_type> f =
        hpx::agas::on_symbol_namespace_event(name, true);
    HPX_TEST(!f.is_ready());

    hpx::id_type const id = hpx::new_<test_server>(remote).get();
    HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, id));

    hpx::id_type const result = f.get();
    HPX_TEST(same_object(result, id));
    HPX_TEST(hpx::naming::detail::has_credits(result.get_gid()));

    HPX_TEST(
        hpx::agas::unregister_name(hpx::launch::sync, name) != hpx::invalid_id);
}

///////////////////////////////////////////////////////////////////////////////
// Every resolve splits the credit of the stored gid in half, both halves end
// up with the same credit. Resolve the name until the returned id (and with it
// the stored gid) is left with the smallest possible credit (log2(credit) ==
// 1); the next split has to request new credits from the owner of the id.
//
// All resolved ids are returned and have to be kept alive until the end of
// the test: dropping them would queue decref requests on this locality that
// would satisfy the incref locally, without a round trip.
std::vector<hpx::id_type> exhaust_credits(
    std::string const& name, hpx::id_type const& id)
{
    std::vector<hpx::id_type> resolved;
    for (std::size_t i = 0; i != 64; ++i)
    {
        hpx::id_type r = hpx::agas::resolve_name(hpx::launch::sync, name);
        HPX_TEST(same_object(r, id));

        auto const log2credit =
            hpx::naming::detail::get_log2credit_from_gid(r.get_gid());
        resolved.push_back(r);

        if (log2credit == 1)
            break;
    }
    HPX_TEST_EQ(
        hpx::naming::detail::get_log2credit_from_gid(resolved.back().get_gid()),
        static_cast<std::int16_t>(1));
    return resolved;
}

// A subscription to a name that is bound to a gid with exhausted credits must
// not wait for the incref round trip to the gid's owner.
void test_on_event_exhausted_credits(hpx::id_type const& remote)
{
    std::string const name = "/0/symbol_namespace_on_event_split/exhausted";

    hpx::id_type const id = hpx::new_<test_server>(remote).get();
    HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, id));

    std::vector<hpx::id_type> const resolved = exhaust_credits(name, id);

    // Block the only worker thread of locality 1, it won't be able to answer
    // the incref request before the block ends. Give the action some time to
    // start executing.
    hpx::future<void> blocked =
        hpx::async(block_worker_thread_action(), remote, block_duration_ms);
    hpx::this_thread::sleep_for(std::chrono::milliseconds(500));

    hpx::chrono::high_resolution_timer timer;

    hpx::future<hpx::id_type> f =
        hpx::agas::on_symbol_namespace_event(name, true);

    // The subscription has to return without waiting for locality 1. Its
    // future can't be ready yet, as the split of the credit is still in
    // flight.
    double const elapsed = timer.elapsed();
    HPX_TEST_LT(elapsed, block_duration_ms / 2000.0);
    HPX_TEST(!f.is_ready());

    // Detach the name while the subscription is waiting for its incref.
    // Unbind must hand back the replenished credits, not the old balance.
    auto removal = hpx::agas::unregister_name(name);
    hpx::id_type const removed = removal.get();
    HPX_TEST(same_object(removed, id));
    HPX_TEST_EQ(hpx::naming::detail::get_credit_from_gid(removed.get_gid()),
        std::int64_t(HPX_GLOBALCREDIT_INITIAL));

    hpx::id_type const result = f.get();
    HPX_TEST(same_object(result, id));
    HPX_TEST(hpx::naming::detail::has_credits(result.get_gid()));
    blocked.get();
}

// Registering an id with exhausted credits under a name has to request new
// credits from the id's owner first. The blocking register_name must not wait
// for that for longer than the AGAS RPC timeout either, also if the name's
// symbol namespace is local. The registration completes once the owner has
// answered.
void test_register_exhausted_credits_bounded(hpx::id_type const& remote)
{
    std::string const name = "/0/symbol_namespace_on_event_split/exhaust";
    std::string const registered =
        "/0/symbol_namespace_on_event_split/registered";

    hpx::id_type const id = hpx::new_<test_server>(remote).get();
    HPX_TEST(hpx::agas::register_name(hpx::launch::sync, name, id));

    std::vector<hpx::id_type> const resolved = exhaust_credits(name, id);

    auto const old_timeout = hpx::agas::get_rpc_timeout();
    HPX_TEST(hpx::agas::set_rpc_timeout(
        hpx::chrono::steady_duration(std::chrono::milliseconds(300))));

    // Block the only worker thread of locality 1, see above.
    hpx::future<void> blocked =
        hpx::async(block_worker_thread_action(), remote, block_duration_ms);
    hpx::this_thread::sleep_for(std::chrono::milliseconds(500));

    hpx::chrono::high_resolution_timer timer;

    hpx::error_code ec(hpx::throwmode::lightweight);
    HPX_TEST(!hpx::agas::register_name(
        hpx::launch::sync, registered, resolved.back(), ec));

    double const elapsed = timer.elapsed();
    HPX_TEST(ec.value() == static_cast<int>(hpx::error::future_wait_timed_out));
    HPX_TEST_LT(elapsed, block_duration_ms / 2000.0);

    blocked.get();
    hpx::agas::set_rpc_timeout(old_timeout);

    // The registration went on after the caller stopped waiting: once
    // locality 1 has answered, the name is bound, to a gid with credits of
    // its own.
    hpx::id_type bound;
    for (int i = 0; i != 100 && !bound; ++i)
    {
        hpx::error_code resolve_ec(hpx::throwmode::lightweight);
        bound =
            hpx::agas::resolve_name(hpx::launch::sync, registered, resolve_ec);
        if (!bound)
        {
            hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
    HPX_TEST(same_object(bound, id));
    HPX_TEST(hpx::naming::detail::has_credits(bound.get_gid()));

    HPX_TEST(hpx::agas::unregister_name(hpx::launch::sync, registered) !=
        hpx::invalid_id);
    HPX_TEST(
        hpx::agas::unregister_name(hpx::launch::sync, name) != hpx::invalid_id);
}

///////////////////////////////////////////////////////////////////////////////
int hpx_main()
{
    std::vector<hpx::id_type> const remotes = hpx::find_remote_localities();
    HPX_TEST(!remotes.empty());

    if (!remotes.empty())
    {
        // locality 1 owns the gids used below
        hpx::id_type const remote = remotes.front();

        test_on_event_fast_path(remote);
        test_on_event_before_bind(remote);
        test_on_event_exhausted_credits(remote);
        test_register_exhausted_credits_bounded(remote);
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
