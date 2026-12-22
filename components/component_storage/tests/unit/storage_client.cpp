//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that a component_storage client created from the id of a storage
// refers to that storage, like any other client, also where HPX creates the
// clients itself (hpx::new_ for several storages, hpx::local_new). Created
// from the id of a locality, it still creates a new storage there.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

using hpx::components::component_storage;
using storage_server = hpx::components::server::component_storage;

///////////////////////////////////////////////////////////////////////////////
// The number of storages living on this locality
std::int64_t count_storages()
{
    return static_cast<std::int64_t>(hpx::components::instance_count(
        hpx::components::get_component_type<storage_server>()));
}
HPX_PLAIN_ACTION(count_storages, count_storages_action)

std::int64_t storages_on(hpx::id_type const& locality)
{
    return count_storages_action()(locality);
}

// The storage is on the given locality and empty
void check_storage(component_storage const& storage, hpx::id_type const& where)
{
    HPX_TEST(!hpx::naming::is_locality(storage.get_id()));
    HPX_TEST_EQ(
        hpx::get_colocation_id(hpx::launch::sync, storage.get_id()), where);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
}

///////////////////////////////////////////////////////////////////////////////
void test_client(hpx::id_type const& where)
{
    std::int64_t const before = storages_on(where);

    // The recommended way, and the deprecated one: both create one storage
    component_storage const created = hpx::new_<component_storage>(where);
    check_storage(created, where);
    component_storage const deprecated(where);
    check_storage(deprecated, where);
    HPX_TEST(created.get_id() != deprecated.get_id());
    HPX_TEST_EQ(storages_on(where), before + 2);

    // A client created from the id of a storage refers to that storage
    {
        component_storage const same(created.get_id());
        HPX_TEST_EQ(same.get_id(), created.get_id());
        HPX_TEST_EQ(storages_on(where), before + 2);
    }

    // hpx::new_ for several storages creates the clients from their ids
    {
        std::vector<component_storage> const storages =
            hpx::new_<component_storage[]>(where, 3).get();
        HPX_TEST_EQ(storages.size(), std::size_t(3));

        std::set<hpx::id_type> ids;
        for (component_storage const& storage : storages)
        {
            check_storage(storage, where);
            ids.insert(storage.get_id());
        }
        HPX_TEST_EQ(ids.size(), std::size_t(3));
        HPX_TEST_EQ(storages_on(where), before + 5);
    }
}

// hpx::local_new creates the client from the id of the new storage
void test_local_new(hpx::id_type const& here)
{
    std::int64_t const before = storages_on(here);

    component_storage const storage = hpx::local_new<component_storage>();
    check_storage(storage, here);
    HPX_TEST_EQ(storages_on(here), before + 1);
}

int main()
{
    for (hpx::id_type const& where : hpx::find_all_localities())
    {
        test_client(where);
    }
    test_local_new(hpx::find_here());

    return hpx::util::report_errors();
}
#endif
