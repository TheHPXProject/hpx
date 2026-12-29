//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Store components in a component_storage while the answer of the storage is
// lost (#8864). The component must exist exactly once afterwards, and all
// localities have to agree on where it is.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using hpx::components::component_storage;
using hpx::components::testing::store_stage;

///////////////////////////////////////////////////////////////////////////////
// counts its instances, to see whether the references to it are given back
struct counted_server : hpx::components::component_base<counted_server>
{
    counted_server()
    {
        ++alive;
    }
    ~counted_server()
    {
        --alive;
    }

    static std::atomic<int> alive;
};
std::atomic<int> counted_server::alive(0);

using counted_type = hpx::components::component<counted_server>;
HPX_REGISTER_COMPONENT(counted_type, counted_server)

struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;
    explicit test_server(int value, hpx::id_type const& ref = hpx::invalid_id)
      : value_(value)
      , ref_(ref)
    {
    }

    test_server(test_server const& rhs)
      : base_type(rhs)
      , value_(rhs.value_)
      , ref_(rhs.ref_)
    {
    }
    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    // changes the value, so that a second instance would be noticed
    int increment()
    {
        return ++value_;
    }
    hpx::id_type where() const
    {
        return hpx::find_here();
    }

    HPX_DEFINE_COMPONENT_ACTION(test_server, increment)
    HPX_DEFINE_COMPONENT_ACTION(test_server, where)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & value_ & ref_;
        // clang-format on
    }

    int value_ = 0;
    hpx::id_type ref_;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using increment_action = test_server::increment_action;
HPX_REGISTER_ACTION_DECLARATION(increment_action)
HPX_REGISTER_ACTION(increment_action)

using where_action = test_server::where_action;
HPX_REGISTER_ACTION_DECLARATION(where_action)
HPX_REGISTER_ACTION(where_action)

///////////////////////////////////////////////////////////////////////////////
// executed on the locality of the storage
void lose_answers(std::vector<int> const& stages)
{
    if (stages.empty())
    {
        hpx::components::testing::set_store_hook({});
        return;
    }
    hpx::components::testing::set_store_hook([stages](store_stage s) {
        if (std::find(stages.begin(), stages.end(), static_cast<int>(s)) !=
            stages.end())
        {
            HPX_THROW_EXCEPTION(hpx::error::network_error, "lose_answers",
                "the answer was lost (thrown by the test at stage {})",
                static_cast<int>(s));
        }
    });
}
HPX_PLAIN_ACTION(lose_answers, lose_answers_action)

// Let the storage wait before it finishes storing an object
std::atomic<bool> store_blocked(false);
std::atomic<bool> store_waiting(false);

void block_store()
{
    store_waiting = false;
    store_blocked = true;
    hpx::components::testing::set_store_hook([](store_stage s) {
        if (s == store_stage::bound)
        {
            store_waiting = true;
            hpx::util::yield_while([] { return store_blocked.load(); });
        }
    });
}
HPX_PLAIN_ACTION(block_store, block_store_action)

void wait_until_blocked()
{
    hpx::util::yield_while([] { return !store_waiting.load(); });
}
HPX_PLAIN_ACTION(wait_until_blocked, wait_until_blocked_action)

void unblock_store()
{
    store_blocked = false;
    hpx::components::testing::set_store_hook({});
}
HPX_PLAIN_ACTION(unblock_store, unblock_store_action)

int increment_from_here(hpx::id_type const& id)
{
    return increment_action()(id);
}
HPX_PLAIN_ACTION(increment_from_here, increment_from_here_action)

struct lost_answers
{
    template <typename... Stages>
    explicit lost_answers(hpx::id_type const& where, Stages... stages)
      : where_(where)
    {
        lose_answers_action()(
            where_, std::vector<int>{static_cast<int>(stages)...});
    }
    ~lost_answers()
    {
        lose_answers_action()(where_, std::vector<int>());
    }

    hpx::id_type where_;
};

///////////////////////////////////////////////////////////////////////////////
template <typename F>
bool wait_for(F&& f)
{
    for (int i = 0; i != 500; ++i)
    {
        if (f())
            return true;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

// Calls from all localities have to reach the same instance
void test_single_instance(hpx::id_type const& id, int value)
{
    for (hpx::id_type const& locality : hpx::find_all_localities())
    {
        HPX_TEST_EQ(increment_from_here_action()(locality, id), ++value);
    }
    HPX_TEST_EQ(increment_action()(id), ++value);
}

hpx::error store_error(hpx::id_type const& id, hpx::id_type const& storage,
    std::string* what = nullptr)
{
    try
    {
        hpx::components::migrate_to_storage<test_server>(id, storage).get();
    }
    catch (hpx::exception const& e)
    {
        if (what != nullptr)
            *what = e.what();
        return e.get_error();
    }
    return hpx::error::success;
}

///////////////////////////////////////////////////////////////////////////////
// The storage never got the object, it stays where it is
void test_not_stored(hpx::id_type const& storage_locality)
{
    hpx::id_type const here = hpx::find_here();
    component_storage const storage =
        hpx::new_<component_storage>(storage_locality);
    {
        hpx::id_type const id = hpx::new_<test_server>(
            here, 1, hpx::new_<counted_server>(here).get())
                                    .get();
        {
            lost_answers const lost(storage_locality, store_stage::received);
            HPX_TEST(
                store_error(id, storage.get_id()) == hpx::error::network_error);
        }
        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
        HPX_TEST_EQ(where_action()(id), here);
        test_single_instance(id, 1);
        HPX_TEST_EQ(counted_server::alive.load(), 1);

        // the next attempt isn't affected
        HPX_TEST(store_error(id, storage.get_id()) == hpx::error::success);
        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
        HPX_TEST_EQ(
            hpx::components::migrate_from_storage<test_server>(id).get(), id);
        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
    }

    // all references were given back
    HPX_TEST(wait_for([] { return counted_server::alive == 0; }));
}

// The storage has the object, the migration succeeds although the answer is
// lost
void test_stored(hpx::id_type const& storage_locality)
{
    hpx::id_type const here = hpx::find_here();
    component_storage const storage =
        hpx::new_<component_storage>(storage_locality);
    {
        hpx::id_type const id = hpx::new_<test_server>(
            here, 1, hpx::new_<counted_server>(here).get())
                                    .get();
        {
            lost_answers const lost(storage_locality, store_stage::bound);
            HPX_TEST(store_error(id, storage.get_id()) == hpx::error::success);
        }
        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
        HPX_TEST_EQ(counted_server::alive.load(), 1);

        HPX_TEST_EQ(
            hpx::components::migrate_from_storage<test_server>(id).get(), id);
        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
        HPX_TEST_EQ(where_action()(id), here);
        test_single_instance(id, 1);
        HPX_TEST_EQ(counted_server::alive.load(), 1);
    }
    HPX_TEST(wait_for([] { return counted_server::alive == 0; }));
}

// The same for an object that is created in the storage
void test_create_stored(hpx::id_type const& storage_locality)
{
    component_storage const storage =
        hpx::new_<component_storage>(storage_locality);
    {
        hpx::id_type id;
        {
            lost_answers const lost(storage_locality, store_stage::bound);
            id = hpx::new_<test_server>(hpx::components::stored(storage), 1)
                     .get();
        }
        HPX_TEST_NEQ(id, hpx::invalid_id);
        HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
        HPX_TEST_EQ(
            hpx::components::migrate_from_storage<test_server>(id).get(), id);
        test_single_instance(id, 1);
    }

    bool caught = false;
    try
    {
        lost_answers const lost(storage_locality, store_stage::received);
        hpx::new_<test_server>(hpx::components::stored(storage), 1).get();
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::network_error;
    }
    HPX_TEST(caught);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
}

hpx::components::server::component_data make_data()
{
    return hpx::components::server::component_data(std::vector<char>(8));
}

std::optional<std::vector<std::uint64_t>> no_positions()
{
    return std::nullopt;
}

// Ask the storage while it is still storing the object, it answers only once it
// knows the outcome
void test_ask_early(hpx::id_type const& storage_locality)
{
    using server = hpx::components::server::component_storage;

    hpx::id_type const here = hpx::find_here();
    component_storage const storage =
        hpx::new_<component_storage>(storage_locality);
    hpx::id_type const id = hpx::new_<test_server>(here, 1).get();
    hpx::id_type const unmanaged(
        id.get_gid(), hpx::id_type::management_type::unmanaged);
    hpx::naming::address const addr = hpx::agas::resolve(hpx::launch::sync, id);

    std::uint64_t const attempt = server::next_store_attempt();
    block_store_action()(storage_locality);

    hpx::future<hpx::id_type> stored = hpx::async<server::store_action>(
        storage.get_id(), make_data(), std::vector<hpx::naming::gid_type>(),
        no_positions(), unmanaged, addr, attempt);
    wait_until_blocked_action()(storage_locality);

    hpx::future<bool> confirmed = hpx::async<server::confirm_store_action>(
        storage.get_id(), id.get_gid(), attempt);
    HPX_TEST(confirmed.wait_for(std::chrono::milliseconds(200)) ==
        hpx::future_status::timeout);

    unblock_store_action()(storage_locality);
    HPX_TEST(confirmed.get());
    stored.get();

    // the object was never migrated, bind the id to it again
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
    server::migrate_from_here_action()(storage.get_id(), id.get_gid());
    HPX_TEST(hpx::agas::bind(
        hpx::launch::sync, unmanaged.get_gid(), addr, addr.locality_));
    test_single_instance(id, 1);
}

// The object is re-created elsewhere before the storage is asked: the storage
// must not bind the id to itself again
void test_ask_after_recreation(hpx::id_type const& storage_locality)
{
    using server = hpx::components::server::component_storage;

    hpx::id_type const here = hpx::find_here();
    component_storage const storage =
        hpx::new_<component_storage>(storage_locality);
    hpx::id_type const id = hpx::new_<test_server>(here, 1).get();
    hpx::id_type const unmanaged(
        id.get_gid(), hpx::id_type::management_type::unmanaged);
    hpx::naming::address const addr = hpx::agas::resolve(hpx::launch::sync, id);

    std::uint64_t const attempt = server::next_store_attempt();
    server::store_action()(storage.get_id(), make_data(),
        std::vector<hpx::naming::gid_type>(), no_positions(), unmanaged, addr,
        attempt);
    HPX_TEST(hpx::agas::bind(
        hpx::launch::sync, unmanaged.get_gid(), addr, addr.locality_));

    HPX_TEST(server::confirm_store_action()(
        storage.get_id(), id.get_gid(), attempt));
    test_single_instance(id, 1);

    server::migrate_from_here_action()(storage.get_id(), id.get_gid());
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
}

// The data arrives after the caller has given up
void test_late_data(hpx::id_type const& storage_locality)
{
    using server = hpx::components::server::component_storage;

    hpx::id_type const here = hpx::find_here();
    component_storage const storage =
        hpx::new_<component_storage>(storage_locality);
    hpx::id_type const id = hpx::new_<test_server>(here, 1).get();

    std::uint64_t const attempt = server::next_store_attempt();
    HPX_TEST_NEQ(attempt, std::uint64_t(0));
    HPX_TEST_NEQ(attempt, server::next_store_attempt());

    HPX_TEST(!server::confirm_store_action()(
        storage.get_id(), id.get_gid(), attempt));

    bool caught = false;
    try
    {
        hpx::id_type const unmanaged(
            id.get_gid(), hpx::id_type::management_type::unmanaged);
        server::store_action()(storage.get_id(), make_data(),
            std::vector<hpx::naming::gid_type>(), no_positions(), unmanaged,
            hpx::agas::resolve(hpx::launch::sync, id), attempt);
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::invalid_status;
    }
    HPX_TEST(caught);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
    HPX_TEST_EQ(where_action()(id), here);
    test_single_instance(id, 1);
}

// The storage has moved to another locality before it is asked. It knows the
// calls it has handled before, and those it was told not to expect anymore.
void test_ask_migrated_storage(
    hpx::id_type const& storage_locality, hpx::id_type const& target)
{
    using server = hpx::components::server::component_storage;

    hpx::id_type const here = hpx::find_here();
    component_storage const storage =
        hpx::new_<component_storage>(storage_locality);

    struct object
    {
        hpx::id_type id = hpx::new_<test_server>(hpx::find_here(), 1).get();
        hpx::id_type unmanaged{
            id.get_gid(), hpx::id_type::management_type::unmanaged};
        hpx::naming::address addr = hpx::agas::resolve(hpx::launch::sync, id);
        std::uint64_t attempt = server::next_store_attempt();
    };
    object const stored, unconfirmed, abandoned, failed;

    auto const store = [&](object const& o) {
        try
        {
            server::store_action()(storage.get_id(), make_data(),
                std::vector<hpx::naming::gid_type>(), no_positions(),
                o.unmanaged, o.addr, o.attempt);
        }
        catch (hpx::exception const& e)
        {
            return e.get_error();
        }
        return hpx::error::success;
    };
    auto const confirm = [&](object const& o) {
        return server::confirm_store_action()(
            storage.get_id(), o.id.get_gid(), o.attempt);
    };

    HPX_TEST(store(stored) == hpx::error::success);
    {
        lost_answers const lost(storage_locality, store_stage::bound);
        HPX_TEST(store(unconfirmed) == hpx::error::network_error);
    }
    HPX_TEST(!confirm(abandoned));
    {
        lost_answers const lost(storage_locality, store_stage::received);
        HPX_TEST(store(failed) == hpx::error::network_error);
    }

    hpx::components::migrate<server>(storage.get_id(), target).get();
    HPX_TEST_EQ(
        hpx::get_colocation_id(hpx::launch::sync, storage.get_id()), target);

    HPX_TEST(confirm(stored));
    HPX_TEST(confirm(unconfirmed));
    HPX_TEST(store(abandoned) == hpx::error::invalid_status);
    HPX_TEST(!confirm(failed));
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(2));

    // the storage knew that this call had failed, it doesn't remember it as
    // one that may still arrive
    HPX_TEST(store(failed) == hpx::error::success);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(3));

    // the objects were never migrated, bind the ids to them again
    for (object const* o : {&stored, &unconfirmed, &failed})
    {
        server::migrate_from_here_action()(storage.get_id(), o->id.get_gid());
        HPX_TEST(hpx::agas::bind(hpx::launch::sync, o->unmanaged.get_gid(),
            o->addr, o->addr.locality_));
    }
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
    for (object const* o : {&stored, &unconfirmed, &abandoned, &failed})
    {
        HPX_TEST_EQ(where_action()(o->id), here);
        test_single_instance(o->id, 1);
    }
}

// The storage can't be asked either. This is reported as an error of its own,
// and the object is used where it was, whether the storage has its data or not.
void test_unknown_outcome(
    hpx::id_type const& storage_locality, store_stage stage)
{
    hpx::id_type const here = hpx::find_here();
    component_storage const storage =
        hpx::new_<component_storage>(storage_locality);
    hpx::id_type const id = hpx::new_<test_server>(here, 1).get();
    {
        lost_answers const lost(
            storage_locality, stage, store_stage::confirming);
        std::string what;
        HPX_TEST(store_error(id, storage.get_id(), &what) ==
            hpx::error::unknown_error);

        // both errors are reported
        for (store_stage const s : {stage, store_stage::confirming})
        {
            HPX_TEST(
                what.find("test at stage " +
                    std::to_string(static_cast<int>(s))) != std::string::npos);
        }
    }
    HPX_TEST_EQ(where_action()(id), here);
    test_single_instance(id, 1);

    // storing the object again replaces the data that was left behind
    HPX_TEST(store_error(id, storage.get_id()) == hpx::error::success);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
    HPX_TEST_EQ(
        hpx::components::migrate_from_storage<test_server>(id).get(), id);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));

    // the current state came back, not the one that was left behind
    test_single_instance(
        id, static_cast<int>(hpx::find_all_localities().size()) + 2);
}

int hpx_main()
{
    for (hpx::id_type const& locality : hpx::find_all_localities())
    {
        test_not_stored(locality);
        test_stored(locality);
        test_create_stored(locality);
        test_ask_early(locality);
        test_ask_after_recreation(locality);
        test_late_data(locality);
        for (hpx::id_type const& target : hpx::find_all_localities())
        {
            test_ask_migrated_storage(locality, target);
        }
        test_unknown_outcome(locality, store_stage::received);
        test_unknown_outcome(locality, store_stage::bound);
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    HPX_TEST_EQ(hpx::init(argc, argv), 0);
    return hpx::util::report_errors();
}
#endif
