//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test checks that AGAS refuses to commit a migration to an address that
// it wouldn't bind otherwise either (see primary_namespace::bind_gid()): one
// with an invalid component type, or without the locality that owns it (which
// the caller's side rejects already). The commit returns false then, the
// migration stays in progress until the caller ends it, and the object keeps
// its binding: it still answers where it was.
//
// It also checks that a migration can be committed if a request that has waited
// for the previous migration of the same object resumes only after this one has
// begun, and that marking an old instance of an object as migrated does not
// affect a newer instance of the same object on the same locality.

#include <hpx/config.hpp>
#include <hpx/modules/components_base.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/modules/agas.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cstddef>
#include <utility>

///////////////////////////////////////////////////////////////////////////////
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    test_server() = default;

    explicit test_server(int const data)
      : data_(data)
    {
    }

    [[nodiscard]] int get_data() const
    {
        return data_;
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, get_data, get_data_action)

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

using get_data_action = test_server::get_data_action;
HPX_REGISTER_ACTION(get_data_action)

///////////////////////////////////////////////////////////////////////////////
// Begins a migration of the object, tries to commit it to the given (broken)
// version of its current address, and ends the migration again. Returns the
// result of the commit.
template <typename Break>
bool commit_broken_address(hpx::id_type const& id, Break&& break_address)
{
    // begin_migration returns where the object lives, here this locality
    auto [bound_to, addr] = hpx::agas::begin_migration(id).get();
    HPX_TEST_EQ(bound_to, hpx::find_here());

    hpx::naming::address broken = addr;
    break_address(broken);

    bool const committed = hpx::agas::end_migration(id, broken);
    if (!committed)
    {
        // The migration is still in progress, end it as the caller of a
        // refused commit does.
        hpx::agas::end_migration(id);
    }
    return committed;
}

// A request for the object waits for the end of a first migration. A second
// migration begins before the request runs again: the request must not make
// AGAS forget about the second migration, which could not be committed then.
// The order is certain only if this locality runs a single worker thread (the
// default for tests): nothing else runs between two calls that don't suspend.
void test_late_waiter(hpx::id_type const& id)
{
    // let all other threads run until they wait or have finished
    auto const run_others = [] {
        for (std::size_t i = 0; i != 100; ++i)
        {
            hpx::this_thread::yield();
        }
    };

    hpx::agas::begin_migration(id).get();

    std::atomic<bool> started{false};
    hpx::future<hpx::id_type> request = hpx::async([&] {
        // relaxed: nothing else is published through this flag
        started.store(true, std::memory_order_relaxed);
        return hpx::agas::get_colocation_id(hpx::launch::sync, id);
    });

    while (!started.load(std::memory_order_relaxed))
    {
        hpx::this_thread::yield();
    }
    run_others();
    HPX_TEST(!request.is_ready());

    // This wakes up the request, the next migration begins before it runs.
    hpx::agas::end_migration(id);
    auto const [bound_to, addr] = hpx::agas::begin_migration(id).get();
    HPX_TEST_EQ(bound_to, hpx::find_here());

    // The request runs now, the second migration is still in progress.
    run_others();
    HPX_TEST(hpx::agas::end_migration(id, addr));

    HPX_TEST_EQ(request.get(), hpx::find_here());
}

// The new instance created by a migration that wasn't committed is marked as
// migrated once the migration has ended. The object may have been migrated to the
// same locality again by then: the instance created by that migration must stay
// reachable. The addresses are only compared, never used.
void test_mark_old_instance(hpx::id_type const& id)
{
    hpx::naming::gid_type const gid = id.get_gid();
    hpx::naming::address_type const current =
        hpx::agas::resolve(hpx::launch::sync, id).address_;

    int other = 0;
    hpx::naming::address_type const old = &other;

    auto const is_migrated = [&](hpx::naming::address_type lva) {
        return hpx::agas::was_object_migrated(gid, lva, [] {
            return hpx::components::pinned_ptr();
        }).first;
    };

    // record the current instance, as a migration to this locality does
    hpx::agas::unmark_as_migrated(gid, current, [] {});
    HPX_TEST(!is_migrated(current));

    // another instance: the object is not marked, the function isn't called
    bool called = false;
    HPX_TEST(!hpx::agas::mark_as_migrated(gid, old, [&] {
        called = true;
        return true;
    }));
    HPX_TEST(!called);
    HPX_TEST(!is_migrated(current));

    // the current instance, but the function refuses
    HPX_TEST(!hpx::agas::mark_as_migrated(gid, current, [&] {
        called = true;
        return false;
    }));
    HPX_TEST(called);
    HPX_TEST(!is_migrated(current));

    // the current instance is marked
    HPX_TEST(hpx::agas::mark_as_migrated(gid, current, [] { return true; }));
    HPX_TEST(is_migrated(current));

    // it hasn't been migrated in fact, make it usable again
    hpx::agas::unmark_as_migrated(gid, current, [] {});
    HPX_TEST(!is_migrated(current));
}

int main()
{
    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here(), 42).get();

    hpx::naming::address const before =
        hpx::agas::resolve(hpx::launch::sync, id);

    // A stale cleanup or commit must not touch a newer migration of the
    // same id, even when it is begun by the same locality.
    auto const [old_locality, original, first] =
        hpx::agas::detail::begin_migration(id, true).get();
    auto const receipt = hpx::naming::get_agas_client()
                             .get_local_primary_namespace_service()
                             .migration_commit_receipt(id.get_gid(), first);
    HPX_TEST(receipt && !receipt->load());
    HPX_TEST(
        hpx::agas::detail::end_migration_with_address(id, original, first));
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    auto const here = hpx::get_locality_id();
    // This epoch remains in effect for the rest of the test.
    hpx::parcelset::detail::locality_rejoined(here, 1);
#endif
    auto const [new_locality, current, second] =
        hpx::agas::detail::begin_migration(id, true).get();
    HPX_TEST_NEQ(first, second);
    HPX_TEST(!hpx::agas::detail::end_migration(id, first));
    HPX_TEST(receipt && receipt->load());
    HPX_TEST(
        !hpx::agas::detail::end_migration_with_address(id, original, first));
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
    // The loss handler of epoch zero resumes after admission reopened.
    hpx::naming::get_agas_client().end_migrations_of_locality(here, 0);
#endif
    HPX_TEST(
        hpx::agas::detail::end_migration_with_address(id, current, second));

    // A new address with an invalid component type is refused.
    HPX_TEST(!commit_broken_address(id, [](hpx::naming::address& a) {
        a.type_ = hpx::naming::address::component_invalid;
    }));

    // A new address without the locality owning it is rejected already by
    // the caller's side (an address without a locality is invalid, see
    // naming::address::operator bool), before it reaches AGAS.
    {
        auto [bound_to, addr] = hpx::agas::begin_migration(id).get();
        HPX_TEST_EQ(bound_to, hpx::find_here());

        addr.locality_ = hpx::naming::gid_type();
        bool rejected = false;
        try
        {
            hpx::agas::end_migration(id, addr);
        }
        catch (hpx::exception const& e)
        {
            rejected = e.get_error() == hpx::error::bad_parameter;
        }
        HPX_TEST(rejected);
        hpx::agas::end_migration(id);
    }

    // The object is still bound to where it was, and answers from there.
    hpx::naming::address const after =
        hpx::agas::resolve(hpx::launch::sync, id);
    HPX_TEST(after == before);
    HPX_TEST_EQ(hpx::async<get_data_action>(id).get(), 42);

    // A commit to a valid address (here the current one) still succeeds.
    HPX_TEST(commit_broken_address(id, [](hpx::naming::address&) {}));
    HPX_TEST_EQ(hpx::async<get_data_action>(id).get(), 42);

    test_late_waiter(id);
    HPX_TEST_EQ(hpx::async<get_data_action>(id).get(), 42);

    test_mark_old_instance(id);
    HPX_TEST_EQ(hpx::async<get_data_action>(id).get(), 42);

    return hpx::util::report_errors();
}
#endif
