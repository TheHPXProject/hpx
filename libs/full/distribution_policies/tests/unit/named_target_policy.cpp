//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Tests the named_target distribution policy: objects are created on one
// locality (the target) while another locality (the home) allocates and
// binds their ids.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx_main.hpp>
#include <hpx/include/actions.hpp>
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

// Creates an object with a policy that was sent here: a policy without a home
// names its objects on the locality that uses it
hpx::id_type create_with(hpx::named_target_distribution_policy const& policy)
{
    return hpx::new_<test_server>(policy, 7).get();
}
HPX_PLAIN_ACTION(create_with, create_with_action)

///////////////////////////////////////////////////////////////////////////////
// The locality whose AGAS manages the object's id
std::uint32_t home_of(hpx::id_type const& id)
{
    return hpx::naming::get_locality_id_from_id(id);
}

std::uint32_t locality_of(hpx::id_type const& locality)
{
    return hpx::naming::get_locality_id_from_id(locality);
}

// AGAS deletes objects asynchronously: wait until the given locality holds
// the expected number of test_server instances
bool wait_for_instances(hpx::id_type const& locality, int expected)
{
    for (int i = 0; i != 500; ++i)
    {
        if (get_instances_action()(locality) == expected)
            return true;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

///////////////////////////////////////////////////////////////////////////////
// The object lives on the target, its id is managed by the calling locality
void test_create(hpx::id_type const& here, hpx::id_type const& there)
{
    int const before = get_instances_action()(there);
    {
        hpx::id_type const id =
            hpx::new_<test_server>(hpx::named_target(there), 42).get();

        HPX_TEST_EQ(call_action()(id), there);
        HPX_TEST_EQ(get_value_action()(id), 42);
        HPX_TEST_EQ(home_of(id), locality_of(here));
        HPX_TEST_EQ(get_instances_action()(there), before + 1);
    }

    // releasing the last reference deletes the object on the target
    HPX_TEST(wait_for_instances(there, before));
}

// The policy's default target and home are the calling locality
void test_create_here(hpx::id_type const& here)
{
    hpx::id_type const id = hpx::new_<test_server>(hpx::named_target, 1).get();

    HPX_TEST_EQ(call_action()(id), here);
    HPX_TEST_EQ(home_of(id), locality_of(here));
}

// An explicit home other than the calling locality allocates and binds the id
void test_create_with_home(hpx::id_type const& here, hpx::id_type const& there)
{
    {
        // the object lives here, the other locality manages its id
        hpx::id_type const id =
            hpx::new_<test_server>(hpx::named_target(here, there), 3).get();

        HPX_TEST_EQ(call_action()(id), here);
        HPX_TEST_EQ(get_value_action()(id), 3);
        HPX_TEST_EQ(home_of(id), locality_of(there));
    }
    {
        // both target and home are the other locality
        hpx::id_type const id =
            hpx::new_<test_server>(hpx::named_target(there, there), 4).get();

        HPX_TEST_EQ(call_action()(id), there);
        HPX_TEST_EQ(home_of(id), locality_of(there));
    }
}

// Several objects, each with its own id from the home
void test_bulk_create(hpx::id_type const& here, hpx::id_type const& there)
{
    {
        std::vector<hpx::id_type> const ids =
            hpx::new_<test_server[]>(hpx::named_target(there), 3, 5).get();

        HPX_TEST_EQ(ids.size(), static_cast<std::size_t>(3));
        for (auto const& id : ids)
        {
            HPX_TEST_EQ(call_action()(id), there);
            HPX_TEST_EQ(get_value_action()(id), 5);
            HPX_TEST_EQ(home_of(id), locality_of(here));
        }
    }
    {
        // with a count: the index of each object is passed first
        auto const results = hpx::named_target(there)
                                 .bulk_create<true, test_server>(3, 10)
                                 .get();

        HPX_TEST_EQ(results.size(), static_cast<std::size_t>(1));
        HPX_TEST_EQ(results[0].first, there);

        int expected = 10;
        for (auto const& id : results[0].second)
        {
            HPX_TEST_EQ(get_value_action()(id), expected++);
            HPX_TEST_EQ(home_of(id), locality_of(here));
        }
        HPX_TEST_EQ(expected, 13);
    }
}

// A named object can be migrated like any other: its home rebinds the id
void test_migrate(hpx::id_type const& here, hpx::id_type const& there)
{
    hpx::id_type const id =
        hpx::new_<test_server>(hpx::named_target(there), 11).get();
    HPX_TEST_EQ(call_action()(id), there);

    hpx::id_type const migrated =
        hpx::components::migrate<test_server>(id, hpx::target(here)).get();
    HPX_TEST_EQ(migrated, id);
    HPX_TEST_EQ(call_action()(id), here);
    HPX_TEST_EQ(get_value_action()(id), 11);

    hpx::components::migrate<test_server>(id, hpx::target(there)).get();
    HPX_TEST_EQ(call_action()(id), there);
    HPX_TEST_EQ(home_of(id), locality_of(here));
}

// A policy is serializable: the home it was made with is kept, even if it is
// used elsewhere
void test_serialized_policy(hpx::id_type const& here, hpx::id_type const& there)
{
    {
        // the default home is the locality making the policy, here
        hpx::id_type const id =
            create_with_action()(there, hpx::named_target(here));

        HPX_TEST_EQ(call_action()(id), here);
        HPX_TEST_EQ(get_value_action()(id), 7);
        HPX_TEST_EQ(home_of(id), locality_of(here));
    }
    {
        // an explicit home is kept as well
        hpx::id_type const id =
            create_with_action()(there, hpx::named_target(here, there));

        HPX_TEST_EQ(call_action()(id), here);
        HPX_TEST_EQ(home_of(id), locality_of(there));
    }
    {
        // the predefined instance has neither target nor home: both are the
        // locality using it
        hpx::id_type const id = create_with_action()(there, hpx::named_target);

        HPX_TEST_EQ(call_action()(id), there);
        HPX_TEST_EQ(home_of(id), locality_of(there));
    }
}

///////////////////////////////////////////////////////////////////////////////
int main()
{
    hpx::id_type const here = hpx::find_here();

    test_create_here(here);

    std::vector<hpx::id_type> const others = hpx::find_remote_localities();
    if (!others.empty())
    {
        hpx::id_type const& there = others.front();

        test_create(here, there);
        test_create_with_home(here, there);
        test_bulk_create(here, there);
        test_migrate(here, there);
        test_serialized_policy(here, there);
    }

    return hpx::util::report_errors();
}
#endif
