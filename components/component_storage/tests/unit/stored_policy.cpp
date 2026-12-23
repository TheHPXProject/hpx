//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Tests the stored distribution policy: objects are created directly in a
// component storage, as if they had been migrated there, and become active
// once they are migrated out of it.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/include/components.hpp>
#include <hpx/include/naming.hpp>
#include <hpx/include/runtime.hpp>
#include <hpx/include/serialization.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// The number of test_server instances alive on this locality
std::atomic<int> instances(0);

struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server()
    {
        instances.fetch_add(1, std::memory_order_relaxed);
    }

    explicit test_server(int value)
      : value_(value)
    {
        instances.fetch_add(1, std::memory_order_relaxed);
    }

    // used by bulk_create<true>: the index of the object comes first
    test_server(std::size_t index, int value)
      : value_(static_cast<int>(index) + value)
    {
        instances.fetch_add(1, std::memory_order_relaxed);
    }

    // Components which are migrated need to be copy and move constructible
    test_server(test_server const& rhs)
      : base_type(rhs)
      , value_(rhs.value_)
    {
        instances.fetch_add(1, std::memory_order_relaxed);
    }
    test_server(test_server&& rhs) noexcept
      : value_(rhs.value_)
    {
        instances.fetch_add(1, std::memory_order_relaxed);
    }

    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    ~test_server()
    {
        instances.fetch_sub(1, std::memory_order_relaxed);
    }

    hpx::id_type call() const
    {
        return hpx::find_here();
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, call, call_action)

    int get_value() const
    {
        return value_;
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, get_value, get_value_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & value_;
        // clang-format on
    }

    int value_ = 0;
};

using server_type = hpx::components::component<test_server>;
HPX_REGISTER_COMPONENT(server_type, test_server)

using call_action = test_server::call_action;
HPX_REGISTER_ACTION_DECLARATION(call_action)
HPX_REGISTER_ACTION(call_action)

using get_value_action = test_server::get_value_action;
HPX_REGISTER_ACTION_DECLARATION(get_value_action)
HPX_REGISTER_ACTION(get_value_action)

///////////////////////////////////////////////////////////////////////////////
int get_instances()
{
    return instances.load(std::memory_order_relaxed);
}
HPX_PLAIN_ACTION(get_instances, get_instances_action)

///////////////////////////////////////////////////////////////////////////////
std::uint32_t locality_id(hpx::id_type const& id)
{
    return hpx::naming::get_locality_id_from_id(id);
}

// AGAS deletes objects asynchronously: wait until the storage holds the
// expected number of objects
bool wait_for_size(
    hpx::components::component_storage const& storage, std::size_t expected)
{
    for (int i = 0; i != 500; ++i)
    {
        if (storage.size(hpx::launch::sync) == expected)
            return true;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

///////////////////////////////////////////////////////////////////////////////
// The object is kept by the storage and becomes active where the policy says
void test_create_and_load(hpx::id_type const& here, hpx::id_type const& there,
    hpx::components::component_storage const& storage)
{
    int const here_before = get_instances();
    int const there_before = get_instances_action()(there);

    hpx::id_type const id =
        hpx::new_<test_server>(hpx::components::stored(storage, there), 42)
            .get();

    // the object is stored, not active anywhere: the temporary instance used
    // for serializing it is gone, and the calling locality is its home
    HPX_TEST(wait_for_size(storage, 1));
    HPX_TEST_EQ(get_instances(), here_before);
    HPX_TEST_EQ(get_instances_action()(there), there_before);
    HPX_TEST_EQ(locality_id(id), locality_id(here));

    // loading it activates it on the locality given to the policy
    hpx::id_type const loaded =
        hpx::components::migrate_from_storage<test_server>(id).get();
    HPX_TEST_EQ(loaded, id);
    HPX_TEST(wait_for_size(storage, 0));

    HPX_TEST_EQ(call_action()(id), there);
    HPX_TEST_EQ(get_value_action()(id), 42);
    HPX_TEST_EQ(get_instances_action()(there), there_before + 1);
}

// Without a locality, objects are activated on the locality making the policy
void test_default_where(
    hpx::id_type const& here, hpx::components::component_storage const& storage)
{
    hpx::id_type const id =
        hpx::new_<test_server>(hpx::components::stored(storage), 5).get();
    HPX_TEST(wait_for_size(storage, 1));

    hpx::components::migrate_from_storage<test_server>(id).get();
    HPX_TEST(wait_for_size(storage, 0));

    HPX_TEST_EQ(call_action()(id), here);
    HPX_TEST_EQ(get_value_action()(id), 5);
}

// Releasing the last reference to a stored object deletes it in the storage
void test_release_stored(hpx::components::component_storage const& storage)
{
    {
        hpx::id_type const id =
            hpx::new_<test_server>(hpx::components::stored(storage), 1).get();
        HPX_TEST(wait_for_size(storage, 1));
    }
    HPX_TEST(wait_for_size(storage, 0));
}

// Several objects, each stored on its own
void test_bulk_create(hpx::id_type const& there,
    hpx::components::component_storage const& storage)
{
    auto const results = hpx::components::stored(storage, there)
                             .bulk_create<true, test_server>(3, 10)
                             .get();

    HPX_TEST_EQ(results.size(), static_cast<std::size_t>(1));
    HPX_TEST_EQ(results[0].first, there);
    HPX_TEST_EQ(results[0].second.size(), static_cast<std::size_t>(3));
    HPX_TEST(wait_for_size(storage, 3));

    // the index of each object was passed first
    int expected = 10;
    for (auto const& id : results[0].second)
    {
        hpx::components::migrate_from_storage<test_server>(id).get();
        HPX_TEST_EQ(call_action()(id), there);
        HPX_TEST_EQ(get_value_action()(id), expected++);
    }
    HPX_TEST(wait_for_size(storage, 0));
}

// A policy without a storage reports an error through the future
void test_no_storage()
{
    bool caught = false;
    try
    {
        hpx::new_<test_server>(hpx::components::stored, 1).get();
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::bad_parameter;
    }
    HPX_TEST(caught);
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    hpx::id_type const here = hpx::find_here();

    // the storage and the activation locality are another locality, if there
    // is one
    std::vector<hpx::id_type> const others = hpx::find_remote_localities();
    hpx::id_type const there = others.empty() ? here : others.front();

    hpx::components::component_storage const storage =
        hpx::new_<hpx::components::component_storage>(there);

    test_create_and_load(here, there, storage);
    test_default_where(here, storage);
    test_release_stored(storage);
    test_bulk_create(there, storage);
    test_no_storage();

    return hpx::util::report_errors();
}
#endif
