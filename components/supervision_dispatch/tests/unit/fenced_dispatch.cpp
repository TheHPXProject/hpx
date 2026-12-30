//  Copyright (c) 2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/hpx.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)

#include <hpx/hpx_init.hpp>
#include <hpx/modules/actions.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/supervision.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/supervision_dispatch.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>

// Fixture: a plain action whose invocation count is observable, used as the
// Action wrapped by fenced_action<Action>.

std::atomic<int> invocation_count{0};

int count_invocation()
{
    return invocation_count.fetch_add(1, std::memory_order_relaxed) + 1;
}
HPX_PLAIN_ACTION(count_invocation, count_invocation_action);

int get_invocation_count()
{
    return invocation_count.load(std::memory_order_acquire);
}
HPX_PLAIN_ACTION(get_invocation_count, get_invocation_count_action);

void reset_invocation_count()
{
    invocation_count.store(0, std::memory_order_release);
}
HPX_PLAIN_ACTION(reset_invocation_count, reset_invocation_count_action);

// Fixture: a component that can migrate. Its id names the locality that
// manages it (see hpx::named_target), not necessarily the one it lives on.
// Migrating it serializes it and moves it into the new instance. The tests
// call it one after the other, so its count needs no synchronization.
struct migratable_counter
  : hpx::components::migration_support<
        hpx::components::component_base<migratable_counter>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<migratable_counter>>;

    migratable_counter() = default;

    migratable_counter(migratable_counter const&) = delete;
    migratable_counter& operator=(migratable_counter const&) = delete;

    migratable_counter(migratable_counter&& rhs) noexcept
      : base_type(static_cast<base_type&&>(rhs))
      , count_(rhs.count_)
    {
    }

    migratable_counter& operator=(migratable_counter&&) = delete;

    ~migratable_counter() = default;

    // counts its own invocations, and returns the new count
    int count()
    {
        return ++count_;
    }
    HPX_DEFINE_COMPONENT_ACTION(migratable_counter, count)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & count_;
        // clang-format on
    }

private:
    int count_ = 0;
};

using migratable_counter_component =
    hpx::components::component<migratable_counter>;
HPX_REGISTER_COMPONENT(migratable_counter_component, migratable_counter)

using migratable_counter_count_action = migratable_counter::count_action;
HPX_REGISTER_ACTION_AND_FENCED_DECLARATION(migratable_counter_count_action)
HPX_REGISTER_ACTION_AND_FENCED(migratable_counter_count_action)

// ============================================================================
// Test Cases: Fenced Dispatch
// ============================================================================

namespace {

    // Reach `running` via a legal path: started -> running.
    void reach_running_at_epoch(hpx::id_type const& locality,
        hpx::id_type const& target, std::uint64_t const epoch)
    {
        hpx::supervision::publish_event(hpx::launch::sync, locality, target,
            hpx::supervision::event::started, epoch);
        hpx::supervision::publish_event(hpx::launch::sync, locality, target,
            hpx::supervision::event::running, epoch);
    }
}    // namespace

// No fence anywhere: dispatch_work() resolves normally, wrapped action runs
// exactly once.
void test_dispatch_success(hpx::id_type const& locality)
{
    hpx::sync(reset_invocation_count_action(), locality);

    constexpr std::uint64_t epoch = 0;

    // Join `locality` as a peer to obtain the real dispatch target for it via
    // joined_peer::target.
    hpx::supervision::registry const r(locality);
    hpx::supervision::joined_peer const peer =
        r.join(hpx::launch::sync, locality);

    HPX_TEST_NEQ(peer.target, hpx::invalid_id);
    HPX_TEST_EQ(peer.target, locality);

    hpx::future<int> f = hpx::supervision::dispatch_work(
        count_invocation_action(), peer.target, epoch);

    HPX_TEST(f.get() == 1);
    HPX_TEST_EQ(hpx::sync(get_invocation_count_action(), locality), 1);

    // Wait for the removal, later tests publish events for the same target.
    hpx::supervision::remove_target(hpx::launch::sync, locality, peer.target);
}

// Client-side early-out: target already latched a terminal event before
// dispatch_work() is called. Wrapped action must never dispatch.
void test_dispatch_client_side_fence()
{
    hpx::id_type const locality = hpx::find_here();
    hpx::sync(reset_invocation_count_action(), locality);

    hpx::id_type const target = hpx::find_here();
    constexpr std::uint64_t epoch = 0;

    reach_running_at_epoch(locality, target, epoch);
    hpx::supervision::publish_event(hpx::launch::sync, locality, target,
        hpx::supervision::event::completed, epoch);

    hpx::future<int> f = hpx::supervision::dispatch_work(
        count_invocation_action(), target, epoch);

    bool caught = false;
    try
    {
        f.get();
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST(hpx::get_error(e) == hpx::error::target_fenced);
    }
    HPX_TEST(caught);
    HPX_TEST_EQ(hpx::sync(get_invocation_count_action(), locality), 0);

    hpx::supervision::remove_target(locality, target);
}

// Server-side race: client-side check_admission() returns admitted, but the
// target latches a terminal event before the authoritative re-check inside
// invoke_fenced_action runs. Driven deterministically by publishing between
// the two checks, then calling invoke_fenced_action() directly.
void test_dispatch_server_side_race()
{
    invocation_count = 0;

    hpx::id_type const& target = hpx::find_here();
    constexpr std::uint64_t epoch = 0;

    HPX_TEST(hpx::supervision::check_admission(target, epoch) ==
        hpx::supervision::dispatch_outcome::admitted);

    reach_running_at_epoch(hpx::find_here(), target, epoch);
    hpx::supervision::publish_event(hpx::launch::sync, hpx::find_here(), target,
        hpx::supervision::event::completed, epoch);

    bool caught = false;
    try
    {
        hpx::supervision::invoke_fenced_action(
            count_invocation_action(), target, epoch);
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST(hpx::get_error(e) == hpx::error::target_fenced);
    }
    HPX_TEST(caught);
    HPX_TEST_EQ(invocation_count.load(), 0);

    hpx::supervision::remove_target(target);
}

// Terminal latch is scoped to the epoch it was recorded under: dispatch
// under a newer epoch is admitted -- guards against an overly-broad re-check
// that ignores epoch.
void test_dispatch_epoch_mismatch_not_fenced()
{
    hpx::id_type const locality = hpx::find_here();
    hpx::sync(reset_invocation_count_action(), locality);

    hpx::id_type const target = hpx::find_here();
    constexpr std::uint64_t fenced_epoch = 1;
    constexpr std::uint64_t other_epoch = 2;

    reach_running_at_epoch(locality, target, fenced_epoch);
    hpx::supervision::publish_event(hpx::launch::sync, locality, target,
        hpx::supervision::event::completed, fenced_epoch);

    hpx::future<int> f =
        hpx::supervision::dispatch_work<count_invocation_action>(
            target, other_epoch);

    HPX_TEST(f.get() == 1);
    HPX_TEST_EQ(hpx::sync(get_invocation_count_action(), locality), 1);

    hpx::supervision::remove_target(locality, target);
}

// The target moved on to a newer epoch without ever latching a terminal event:
// dispatch under the older epoch is fenced, dispatch under the current one
// runs. For a remote target this locality has no state recorded for it, so it
// is the re-check on the target's own locality that rejects the dispatch.
void test_dispatch_superseded_epoch_fenced(hpx::id_type const& locality)
{
    hpx::sync(reset_invocation_count_action(), locality);

    constexpr std::uint64_t old_epoch = 1;
    constexpr std::uint64_t current_epoch = 2;

    reach_running_at_epoch(locality, locality, old_epoch);
    reach_running_at_epoch(locality, locality, current_epoch);

    if (locality != hpx::find_here())
    {
        HPX_TEST(hpx::supervision::check_admission(locality, old_epoch) ==
            hpx::supervision::dispatch_outcome::admitted);
    }

    bool caught = false;
    try
    {
        hpx::supervision::dispatch_work<count_invocation_action>(
            locality, old_epoch)
            .get();
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST(hpx::get_error(e) == hpx::error::target_fenced);
    }
    HPX_TEST(caught);
    HPX_TEST_EQ(hpx::sync(get_invocation_count_action(), locality), 0);

    hpx::future<int> f =
        hpx::supervision::dispatch_work<count_invocation_action>(
            locality, current_epoch);
    HPX_TEST_EQ(f.get(), 1);

    hpx::supervision::remove_target(hpx::launch::sync, locality, locality);
}

// Both fenced paths (client-side, server-side) must report the same error code
// so callers only need a single catch clause. Assert on
// hpx::error::target_fenced only, never on message text.
void test_fenced_error_code_consistent_across_paths(
    hpx::id_type const& remote_locality)
{
    HPX_TEST_NEQ(hpx::find_here(), remote_locality);

    hpx::sync(reset_invocation_count_action(), remote_locality);

    hpx::id_type const client_side_target = hpx::find_here();
    hpx::id_type const& server_side_target = remote_locality;
    constexpr std::uint64_t epoch = 0;

    reach_running_at_epoch(hpx::find_here(), client_side_target, epoch);
    hpx::supervision::publish_event(hpx::launch::sync, hpx::find_here(),
        client_side_target, hpx::supervision::event::completed, epoch);

    hpx::error client_side_error{};
    try
    {
        hpx::supervision::dispatch_work<count_invocation_action>(
            client_side_target, epoch)
            .get();
    }
    catch (hpx::exception const& e)
    {
        client_side_error = hpx::get_error(e);
    }

    HPX_TEST(hpx::supervision::check_admission(server_side_target, epoch) ==
        hpx::supervision::dispatch_outcome::admitted);

    reach_running_at_epoch(hpx::find_here(), server_side_target, epoch);
    hpx::supervision::publish_event(hpx::launch::sync, hpx::find_here(),
        server_side_target, hpx::supervision::event::completed, epoch);

    hpx::error server_side_error{};
    try
    {
        hpx::supervision::invoke_fenced_action(
            count_invocation_action(), server_side_target, epoch);
    }
    catch (hpx::exception const& e)
    {
        server_side_error = hpx::get_error(e);
    }

    HPX_TEST(client_side_error == hpx::error::target_fenced);
    HPX_TEST(server_side_error == hpx::error::target_fenced);
    HPX_TEST_EQ(hpx::sync(get_invocation_count_action(), remote_locality), 0);

    hpx::supervision::remove_target(hpx::find_here(), client_side_target);
    hpx::supervision::remove_target(hpx::find_here(), server_side_target);
}

// A component that can migrate, managed here but living on remote_locality:
// its id names this locality. This locality has latched a terminal event for
// itself, which must not fence dispatch to the component, as it doesn't live
// here.
void test_dispatch_migratable_not_fenced_by_home(
    hpx::id_type const& remote_locality)
{
    HPX_TEST_NEQ(hpx::find_here(), remote_locality);

    hpx::id_type const counter = hpx::new_<migratable_counter>(
        hpx::named_target(remote_locality, hpx::find_here()))
                                     .get();
    HPX_TEST_EQ(hpx::naming::get_locality_from_id(counter), hpx::find_here());
    HPX_TEST_EQ(hpx::get_colocation_id(hpx::launch::sync, counter),
        remote_locality);

    constexpr std::uint64_t epoch = 0;
    hpx::id_type const home = hpx::find_here();
    reach_running_at_epoch(home, home, epoch);
    hpx::supervision::publish_event(hpx::launch::sync, home, home,
        hpx::supervision::event::completed, epoch);
    HPX_TEST(hpx::supervision::check_admission(home, epoch) ==
        hpx::supervision::dispatch_outcome::rejected_fenced);

    // The home locality isn't checked
    try
    {
        HPX_TEST_EQ(
            hpx::supervision::dispatch_work<migratable_counter_count_action>(
                counter, epoch)
                .get(),
            1);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_MSG(false, hpx::get_error_what(e).c_str());
    }

    hpx::supervision::remove_target(hpx::launch::sync, home, home);
}

// A component that can migrate, managed here but living on remote_locality,
// whose locality has latched a terminal event: dispatch is fenced by the
// authoritative check on remote_locality, where the component lives.
void test_dispatch_migratable_fenced_where_it_lives(
    hpx::id_type const& remote_locality)
{
    HPX_TEST_NEQ(hpx::find_here(), remote_locality);

    hpx::id_type const counter = hpx::new_<migratable_counter>(
        hpx::named_target(remote_locality, hpx::find_here()))
                                     .get();

    constexpr std::uint64_t epoch = 0;
    reach_running_at_epoch(remote_locality, remote_locality, epoch);
    hpx::supervision::publish_event(hpx::launch::sync, remote_locality,
        remote_locality, hpx::supervision::event::completed, epoch);

    bool caught = false;
    try
    {
        hpx::supervision::dispatch_work<migratable_counter_count_action>(
            counter, epoch)
            .get();
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST(hpx::get_error(e) == hpx::error::target_fenced);
    }
    HPX_TEST(caught);

    // The fenced dispatch didn't reach the component: this is its first call
    HPX_TEST_EQ(hpx::sync<migratable_counter_count_action>(counter), 1);

    hpx::supervision::remove_target(
        hpx::launch::sync, remote_locality, remote_locality);
}

// A component that can migrate left the locality hpx::colocated resolved it
// to before the fenced call arrived there, and now lives on a locality that
// has latched a terminal event. invoke_fenced_action() must not run the
// wrapped action through hpx::sync, which would follow the component to a
// locality that never checked the epoch: it sends the fenced call after the
// component, and the check there fences it. Driven deterministically by
// migrating the component first and then sending the fenced call to the
// locality it left, as a stale resolution would.
void test_dispatch_migratable_follows_migration(
    hpx::id_type const& remote_locality)
{
    HPX_TEST_NEQ(hpx::find_here(), remote_locality);

    hpx::id_type const counter =
        hpx::new_<migratable_counter>(hpx::find_here()).get();
    HPX_TEST(
        hpx::components::migrate<migratable_counter>(counter, remote_locality)
            .get() == counter);

    constexpr std::uint64_t epoch = 0;
    reach_running_at_epoch(remote_locality, remote_locality, epoch);
    hpx::supervision::publish_event(hpx::launch::sync, remote_locality,
        remote_locality, hpx::supervision::event::completed, epoch);

    // this locality isn't fenced, it would admit the call
    HPX_TEST(hpx::supervision::check_admission(hpx::find_here(), epoch) !=
        hpx::supervision::dispatch_outcome::rejected_fenced);

    using fenced_count_action =
        hpx::supervision::make_fenced_action_t<migratable_counter_count_action>;

    bool caught = false;
    try
    {
        hpx::async(fenced_count_action(), hpx::find_here(),
            migratable_counter_count_action(), counter, epoch)
            .get();
    }
    catch (hpx::exception const& e)
    {
        caught = true;
        HPX_TEST(hpx::get_error(e) == hpx::error::target_fenced);
    }
    HPX_TEST(caught);

    // The fenced call didn't reach the component: this is its first call
    HPX_TEST_EQ(hpx::sync<migratable_counter_count_action>(counter), 1);

    hpx::supervision::remove_target(
        hpx::launch::sync, remote_locality, remote_locality);
}

void set_cached_address(
    hpx::id_type const& id, hpx::naming::address const& addr)
{
    hpx::agas::update_cache_entry(id.get_gid(), addr);
}
HPX_PLAIN_ACTION(set_cached_address, set_cached_address_action)

// The locality a component has migrated to may still have the old address in
// its cache. The fenced call must not be sent around forever.
void test_dispatch_migratable_outdated_address(
    hpx::id_type const& remote_locality)
{
    hpx::id_type const counter =
        hpx::new_<migratable_counter>(hpx::find_here()).get();
    hpx::naming::address const old_address =
        hpx::agas::resolve(hpx::launch::sync, counter);

    hpx::components::migrate<migratable_counter>(counter, remote_locality)
        .get();
    set_cached_address_action()(remote_locality, counter, old_address);

    constexpr std::uint64_t epoch = 0;
    reach_running_at_epoch(remote_locality, remote_locality, epoch);

    hpx::future<int> f =
        hpx::supervision::dispatch_work<migratable_counter_count_action>(
            counter, epoch);
    bool const returned =
        f.wait_for(std::chrono::seconds(30)) == hpx::future_status::ready;
    HPX_TEST(returned);
    if (returned)
    {
        HPX_TEST_EQ(f.get(), 1);
    }
    HPX_TEST_EQ(hpx::agas::resolve(hpx::launch::sync, counter).locality_,
        remote_locality.get_gid());

    hpx::supervision::remove_target(
        hpx::launch::sync, remote_locality, remote_locality);
}

// ============================================================================
// Main Test Entry Point
// ============================================================================

int hpx_main()
{
    for (auto const& locality : hpx::find_all_localities())
    {
        test_dispatch_success(locality);
    }

    test_dispatch_client_side_fence();
    test_dispatch_server_side_race();
    test_dispatch_epoch_mismatch_not_fenced();

    for (auto const& locality : hpx::find_all_localities())
    {
        test_dispatch_superseded_epoch_fenced(locality);
    }

    for (auto const& locality : hpx::find_remote_localities())
    {
        test_fenced_error_code_consistent_across_paths(locality);
    }

    for (auto const& locality : hpx::find_remote_localities())
    {
        test_dispatch_migratable_not_fenced_by_home(locality);
        test_dispatch_migratable_fenced_where_it_lives(locality);
        test_dispatch_migratable_follows_migration(locality);
        test_dispatch_migratable_outdated_address(locality);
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
