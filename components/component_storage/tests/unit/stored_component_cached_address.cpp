//  Copyright (c) 2026 Anna-Lena Roth
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that no address is cached for an object while it is kept in a storage:
// it doesn't have one. The storage is on another locality than the object.
// Calls from there have to reach the object after it was re-created, on the
// locality it lived on before or on the one of the storage.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
struct test_server
  : hpx::components::migration_support<
        hpx::components::component_base<test_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<test_server>>;

    test_server() = default;

    explicit test_server(int const value)
      : value_(value)
    {
    }

    // Components which are migrated need to be copy and move constructible
    test_server(test_server const& rhs) = default;
    test_server(test_server&& rhs) noexcept
      : value_(rhs.value_)
    {
    }

    test_server& operator=(test_server const&) = delete;
    test_server& operator=(test_server&&) = delete;

    ~test_server() = default;

    int value() const
    {
        return value_;
    }
    HPX_DEFINE_COMPONENT_ACTION(test_server, value, value_action)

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

using value_action = test_server::value_action;
HPX_REGISTER_ACTION_DECLARATION(value_action)
HPX_REGISTER_ACTION(value_action)

///////////////////////////////////////////////////////////////////////////////
// Whether the address of the object is in the cache of the locality this runs
// on, after it was asked for
bool is_cached(hpx::id_type const& id)
{
    hpx::agas::resolve(hpx::launch::sync, id);

    hpx::naming::address addr;
    return hpx::agas::resolve_cached(id.get_gid(), addr);
}
HPX_PLAIN_ACTION(is_cached, is_cached_action)

int get_value(hpx::id_type const& id)
{
    return value_action()(id);
}
HPX_PLAIN_ACTION(get_value, get_value_action)

///////////////////////////////////////////////////////////////////////////////
void test_stored_component(
    hpx::id_type const& there, hpx::id_type const& target)
{
    hpx::components::component_storage storage =
        hpx::new_<hpx::components::component_storage>(there);

    hpx::id_type const id = hpx::new_<test_server>(hpx::find_here(), 42).get();
    hpx::components::migrate_to_storage<test_server>(id, storage.get_id())
        .get();
    HPX_TEST_EQ(storage.size(hpx::launch::sync), static_cast<std::size_t>(1));

    HPX_TEST(!is_cached_action()(there, id));

    // This locality manages the id and looks it up in its own tables
    hpx::naming::address addr;
    HPX_TEST(hpx::agas::resolve_local(id.get_gid(), addr));
    HPX_TEST(addr.address_ == nullptr);
    HPX_TEST(!hpx::agas::resolve_cached(id.get_gid(), addr));

    hpx::components::migrate_from_storage<test_server>(id, target).get();
    HPX_TEST_EQ(storage.size(hpx::launch::sync), static_cast<std::size_t>(0));

    HPX_TEST_EQ(get_value_action()(there, id), 42);
    HPX_TEST_EQ(get_value(id), 42);
}

int main()
{
    std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
    HPX_TEST_EQ(remote.size(), static_cast<std::size_t>(1));
    if (!remote.empty())
    {
        test_stored_component(remote[0], hpx::find_here());
        test_stored_component(remote[0], remote[0]);
    }
    return hpx::util::report_errors();
}
#endif
