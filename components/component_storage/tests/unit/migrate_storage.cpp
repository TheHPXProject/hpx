//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that a component storage can be migrated with the components stored
// in it: they stay bound to it, can be re-created from it afterwards, and the
// components they refer to stay alive. A migration that fails before it is
// committed leaves the storage as it was.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_main.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/runtime_distributed.hpp>
#include <hpx/modules/testing.hpp>

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// A migratable component that refers to others
struct node_server
  : hpx::components::migration_support<
        hpx::components::component_base<node_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<node_server>>;

    node_server() = default;

    explicit node_server(std::string name)
      : name_(HPX_MOVE(name))
    {
    }

    node_server(node_server const& rhs)
      : base_type(rhs)
      , name_(rhs.name_)
      , refs_(rhs.refs_)
    {
    }
    node_server(node_server&& rhs) noexcept
      : name_(HPX_MOVE(rhs.name_))
      , refs_(HPX_MOVE(rhs.refs_))
    {
    }

    node_server& operator=(node_server const&) = delete;
    node_server& operator=(node_server&&) = delete;

    ~node_server() = default;

    void refer_to(std::vector<hpx::id_type> refs)
    {
        refs_ = HPX_MOVE(refs);
    }
    HPX_DEFINE_COMPONENT_ACTION(node_server, refer_to, refer_to_action)

    std::vector<hpx::id_type> refs() const
    {
        return refs_;
    }
    HPX_DEFINE_COMPONENT_ACTION(node_server, refs, refs_action)

    std::string name() const
    {
        return name_;
    }
    HPX_DEFINE_COMPONENT_ACTION(node_server, name, name_action)

    void rename(std::string name)
    {
        name_ = HPX_MOVE(name);
    }
    HPX_DEFINE_COMPONENT_ACTION(node_server, rename, rename_action)

    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        // clang-format off
        ar & name_ & refs_;
        // clang-format on
    }

    std::string name_;
    std::vector<hpx::id_type> refs_;
};

using node_type = hpx::components::component<node_server>;
HPX_REGISTER_COMPONENT(node_type, node_server)

using refer_to_action = node_server::refer_to_action;
HPX_REGISTER_ACTION_DECLARATION(refer_to_action)
HPX_REGISTER_ACTION(refer_to_action)
using refs_action = node_server::refs_action;
HPX_REGISTER_ACTION_DECLARATION(refs_action)
HPX_REGISTER_ACTION(refs_action)
using name_action = node_server::name_action;
HPX_REGISTER_ACTION_DECLARATION(name_action)
HPX_REGISTER_ACTION(name_action)
using rename_action = node_server::rename_action;
HPX_REGISTER_ACTION_DECLARATION(rename_action)
HPX_REGISTER_ACTION(rename_action)

///////////////////////////////////////////////////////////////////////////////
using hpx::components::component_storage;
using storage_server = hpx::components::server::component_storage;

hpx::id_type make_node(hpx::id_type const& where, std::string const& name)
{
    return hpx::new_<node_server>(where, name).get();
}

void store(hpx::id_type const& id, component_storage const& storage)
{
    hpx::components::migrate_to_storage<node_server>(id, storage.get_id())
        .get();
}

void recreate(hpx::id_type const& id)
{
    hpx::components::migrate_from_storage<node_server>(id).get();
}

void migrate(component_storage const& storage, hpx::id_type const& to)
{
    hpx::components::migrate<storage_server>(storage.get_id(), to).get();
    HPX_TEST_EQ(
        hpx::get_colocation_id(hpx::launch::sync, storage.get_id()), to);
}

// a refers to b and to a living component. b may still be stored, it can't
// be called then.
void check_a(
    hpx::id_type const& a, hpx::id_type const& b, hpx::id_type const& living)
{
    HPX_TEST_EQ(name_action()(a), std::string("a"));

    std::vector<hpx::id_type> const refs = refs_action()(a);
    HPX_TEST_EQ(refs.size(), std::size_t(2));
    if (refs.size() == 2)
    {
        HPX_TEST_EQ(refs[0], b);
        HPX_TEST_EQ(refs[1], living);
        HPX_TEST_EQ(name_action()(refs[1]), std::string("living"));
    }
}

// both are living, b refers to a
void check_all(
    hpx::id_type const& a, hpx::id_type const& b, hpx::id_type const& living)
{
    check_a(a, b, living);
    HPX_TEST_EQ(name_action()(b), std::string("b"));

    std::vector<hpx::id_type> const back = refs_action()(b);
    HPX_TEST(back.size() == 1 && back[0] == a);
}

// here is this locality, there may be another one
void test_migrate(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const storage = hpx::new_<component_storage>(here);

    hpx::id_type const a = make_node(here, "a");
    hpx::id_type const b = make_node(there, "b");
    {
        // Only the stored a refers to it while the storage migrates
        hpx::id_type const living = make_node(there, "living");
        refer_to_action()(a, std::vector<hpx::id_type>{b, living});
    }
    refer_to_action()(b, std::vector<hpx::id_type>{a});

    store(a, storage);
    store(b, storage);

    // There and back again, with the components stored
    migrate(storage, there);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(2));
    migrate(storage, here);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(2));
    migrate(storage, there);

    // A component is re-created from where the storage is now
    recreate(a);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(1));
    hpx::id_type const living = refs_action()(a).at(1);
    check_a(a, b, living);

    // The migrated storage takes components as before
    store(a, storage);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(2));

    migrate(storage, here);
    recreate(a);
    recreate(b);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
    check_all(a, b, living);

    // An empty storage can be migrated too
    migrate(storage, there);
    store(b, storage);
    recreate(b);
    check_all(a, b, living);
}

// The migration fails after the target locality has created the new instance
// of the storage, right before it is committed (see
// hpx::components::testing::set_migration_commit_hook). The new instance is
// discarded, the old one goes on with the stored components and the credits
// of their data: none of them may be given back twice, AGAS would find a
// negative reference count.
void test_rolled_back(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const storage = hpx::new_<component_storage>(here);

    hpx::id_type const a = make_node(here, "a");
    hpx::id_type const b = make_node(there, "b");
    {
        hpx::id_type const living = make_node(there, "living");
        refer_to_action()(a, std::vector<hpx::id_type>{b, living});
    }
    refer_to_action()(b, std::vector<hpx::id_type>{a});

    store(a, storage);
    store(b, storage);

    // The hook runs on the locality the storage is migrated from, i.e. here
    hpx::id_type const id = storage.get_id();
    hpx::components::testing::set_migration_commit_hook(
        [id](hpx::id_type const& migrated) {
            if (migrated == id)
            {
                HPX_THROW_EXCEPTION(hpx::error::bad_request, "test_rolled_back",
                    "the migration fails before it is committed");
            }
        });

    bool caught_exception = false;
    try
    {
        hpx::components::migrate<storage_server>(id, there).get();
    }
    catch (hpx::exception const&)
    {
        caught_exception = true;
    }
    HPX_TEST(caught_exception);

    hpx::components::testing::set_migration_commit_hook({});

    // Nothing has changed
    HPX_TEST_EQ(hpx::get_colocation_id(hpx::launch::sync, id), here);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(2));

    // and the storage can still be migrated
    migrate(storage, there);
    migrate(storage, here);

    recreate(a);
    recreate(b);
    HPX_TEST_EQ(storage.size(hpx::launch::sync), std::size_t(0));
    check_all(a, b, refs_action()(a).at(1));
}

int main()
{
    hpx::id_type const here = hpx::find_here();
    for (hpx::id_type const& there : hpx::find_all_localities())
    {
        test_migrate(here, there);

        // A migration to the same locality does nothing, it can't fail
        if (there != here)
        {
            test_rolled_back(here, there);
        }
    }
    return hpx::util::report_errors();
}
#endif
