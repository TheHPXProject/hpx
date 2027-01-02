//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that a component storage can be restored from a checkpoint: the
// restored components get new ids, and refer to each other as the saved ones
// did, also across storages. Nothing refers to the saved components anymore,
// those go on as they were. Localities with an explicit name are found again
// by their name.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/init.hpp>
#include <hpx/modules/checkpoint.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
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
        ar & name_ & refs_;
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

// Can't be migrated, so it can't be saved: a reference to it has to be
// translated when restoring
struct plain_server : hpx::components::component_base<plain_server>
{
};

using plain_type = hpx::components::component<plain_server>;
HPX_REGISTER_COMPONENT(plain_type, plain_server)

///////////////////////////////////////////////////////////////////////////////
using hpx::components::component_storage;
using hpx::components::server::restored_ids;
using hpx::components::server::saved_component;
using hpx::components::server::storage_checkpoint;
using storage_server = hpx::components::server::component_storage;

hpx::naming::gid_type stripped(hpx::id_type const& id)
{
    return hpx::naming::detail::get_stripped_gid(id.get_gid());
}

hpx::id_type make_node(hpx::id_type const& where, std::string const& name)
{
    return hpx::new_<node_server>(where, name).get();
}

void refer(hpx::id_type const& from, std::vector<hpx::id_type> const& to)
{
    refer_to_action()(from, to);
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

component_storage restore(hpx::util::checkpoint const& c)
{
    component_storage restored;
    hpx::util::restore_checkpoint(c, restored);
    return restored;
}

// Restores a checkpoint into a storage on the given locality.
component_storage restore_on_locality(
    component_storage const& storage, hpx::id_type const& where)
{
    std::string const path = (std::filesystem::temp_directory_path() /
        ("restore_abort_" +
            std::to_string(hpx::naming::get_locality_id_from_id(where)) + "_" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) +
            ".ckp"))
                                 .string();
    hpx::util::save_checkpoint_to_file(storage, path).get();
    component_storage restored =
        hpx::util::restore_checkpoint_from_file<component_storage>(where, path)
            .get();
    std::filesystem::remove(path);
    return restored;
}

template <typename F>
bool fails_with(hpx::error error, F&& f)
{
    try
    {
        f();
    }
    catch (hpx::exception const& e)
    {
        return e.get_error() == error;
    }
    return false;
}

// The restored component that stands for the saved one
hpx::id_type restored_of(restored_ids const& ids, hpx::id_type const& id)
{
    hpx::id_type restored = ids.find(id);
    HPX_TEST(restored);
    return restored;
}

// Installs or removes the restore hook on the locality the action runs on.
// With throw_at > 0 the hook throws on that call.
void install_restore_hook(int throw_at)
{
    if (throw_at == 0)
    {
        hpx::components::testing::set_restore_hook({});
        return;
    }
    auto calls = std::make_shared<std::atomic<int>>(0);
    hpx::components::testing::set_restore_hook([calls, throw_at]() {
        if (++(*calls) == throw_at)
        {
            throw std::runtime_error("restore hook");
        }
    });
}
HPX_PLAIN_ACTION(install_restore_hook, install_restore_hook_action)

// Waits until the storage holds the expected number of components and no
// restored ones that aren't bound yet. Deleted components are removed
// asynchronously by AGAS.
void wait_until_stored(component_storage const& storage, std::size_t expected)
{
    auto const deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(60);
    for (;;)
    {
        if (storage.size(hpx::launch::sync) == expected)
        {
            try
            {
                if (storage.take_checkpoint().get().components.size() ==
                    expected)
                {
                    return;
                }
            }
            // NOLINTNEXTLINE(bugprone-empty-catch)
            catch (hpx::exception const&)
            {
                // restored components that are not bound yet are still there
            }
        }
        if (std::chrono::steady_clock::now() >= deadline)
        {
            HPX_TEST(false);
            return;
        }
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

// Translations of a single id
restored_ids translation(hpx::id_type const& saved, hpx::id_type now)
{
    restored_ids translations;
    translations.add(saved, HPX_MOVE(now));
    return translations;
}

// Checks what a restored component refers to: the restored components, or
// the given ids for anything else, managed or not as before.
void check_refs(hpx::id_type const& id, std::vector<hpx::id_type> const& refs)
{
    std::vector<hpx::id_type> const actual = refs_action()(id);
    HPX_TEST_EQ(actual.size(), refs.size());
    for (std::size_t i = 0; i != actual.size() && i != refs.size(); ++i)
    {
        HPX_TEST(stripped(actual[i]) == stripped(refs[i]));
        HPX_TEST(
            actual[i].get_management_type() == refs[i].get_management_type());
    }
}

///////////////////////////////////////////////////////////////////////////////
// here is this locality (the console), there may be another one
void test_restore(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const storage = hpx::new_<component_storage>(here);

    hpx::id_type const a = make_node(here, "a");
    hpx::id_type const b = make_node(there, "b");
    hpx::id_type const shared = make_node(there, "shared");
    hpx::id_type const living = make_node(there, "living");

    // Stored components refer to each other, to the same one several times,
    // to a living one, which refers back, and to the localities. One of the
    // references is unmanaged, the others keep the component alive.
    refer(a, {b, shared, living, here});
    refer(b, {a, shared, hpx::unmanaged(shared), there});
    refer(living, {a, living});
    store(a, storage);
    store(b, storage);
    store(shared, storage);

    hpx::util::checkpoint const saved =
        hpx::util::save_checkpoint(hpx::launch::sync, storage);

    // (the localities have names here, they are translated without being
    // given, see test_named_localities)
    component_storage const restored = restore(saved);
    restored_ids translations;
    if (here != there)
    {
        translations.add(there, there);
    }
    restored_ids const ids = restored.bind_restored(translations).get();

    // Each saved component is there once, with a new id
    HPX_TEST_EQ(ids.size(), std::size_t(4));
    HPX_TEST_EQ(restored.size(hpx::launch::sync), std::size_t(4));
    for (hpx::id_type const& id : {a, b, shared, living})
    {
        HPX_TEST(stripped(restored_of(ids, id)) != stripped(id));
    }

    // Can't be done twice
    HPX_TEST(fails_with(
        hpx::error::invalid_status, [&]() { restored.bind_restored().get(); }));

    hpx::id_type const ra = restored_of(ids, a);
    hpx::id_type const rb = restored_of(ids, b);
    hpx::id_type const rshared = restored_of(ids, shared);
    hpx::id_type const rliving = restored_of(ids, living);
    for (hpx::id_type const& id : {ra, rb, rshared, rliving})
    {
        recreate(id);
    }
    HPX_TEST_EQ(restored.size(hpx::launch::sync), std::size_t(0));

    // They refer to each other as before, and to the same localities
    check_refs(ra, {rb, rshared, rliving, here});
    check_refs(rb, {ra, rshared, hpx::unmanaged(rshared), there});
    check_refs(rliving, {ra, rliving});
    HPX_TEST_EQ(name_action()(rb), std::string("b"));

    // The references reach the restored components
    std::vector<hpx::id_type> const from_a = refs_action()(ra);
    HPX_TEST_EQ(name_action()(from_a.at(0)), std::string("b"));
    HPX_TEST_EQ(name_action()(from_a.at(1)), std::string("shared"));
    rename_action()(from_a.at(1), "renamed");
    HPX_TEST_EQ(name_action()(refs_action()(rb).at(2)), std::string("renamed"));

    // The saved ones are unchanged
    recreate(shared);
    HPX_TEST_EQ(name_action()(shared), std::string("shared"));
    HPX_TEST_EQ(name_action()(living), std::string("living"));
    check_refs(living, {a, living});

    // break the cycles, otherwise the components are never deleted
    for (hpx::id_type const& id : {ra, rb, rliving, living})
    {
        refer(id, {});
    }
    recreate(a);
    refer(a, {});
    recreate(b);
    refer(b, {});
}

// Components of several storages refer to each other
void test_restore_together(hpx::id_type const& here, hpx::id_type const& there)
{
    // The storages and the components are on both localities
    component_storage const first = hpx::new_<component_storage>(here);
    component_storage const second = hpx::new_<component_storage>(there);

    hpx::id_type const a = make_node(here, "a");
    hpx::id_type const b = make_node(there, "b");
    hpx::id_type const living = make_node(there, "living");

    // All three are saved with each of the checkpoints
    refer(a, {b, living});
    refer(b, {a, living});
    store(a, first);
    store(b, second);

    hpx::util::checkpoint const saved_first =
        hpx::util::save_checkpoint(hpx::launch::sync, first);
    hpx::util::checkpoint const saved_second =
        hpx::util::save_checkpoint(hpx::launch::sync, second);

    // Each checkpoint has the components of the other storage that its own
    // refer to as well, so each of them can be restored on its own.
    {
        restored_ids const ids = restore(saved_first).bind_restored().get();
        HPX_TEST_EQ(ids.size(), std::size_t(3));
        for (auto const& [saved, id] : ids)
        {
            recreate(id);
            refer(id, {});
        }
    }

    // Restored together, they are restored once only
    std::vector<component_storage> const restored{
        restore(saved_first), restore(saved_second)};
    restored_ids const ids = hpx::components::bind_restored(restored).get();

    HPX_TEST_EQ(ids.size(), std::size_t(3));
    hpx::id_type const ra = restored_of(ids, a);
    hpx::id_type const rb = restored_of(ids, b);
    hpx::id_type const rliving = restored_of(ids, living);
    for (hpx::id_type const& id : {ra, rb, rliving})
    {
        recreate(id);
    }
    check_refs(ra, {rb, rliving});
    check_refs(rb, {ra, rliving});
    HPX_TEST_EQ(name_action()(refs_action()(rb).at(0)), std::string("a"));

    refer(ra, {});
    refer(rb, {});
    recreate(a);
    refer(a, {});
    recreate(b);
    refer(b, {});
}

// What can't be restored is refused before anything is bound.
void test_refused(hpx::id_type const& here)
{
    hpx::id_type const a = make_node(here, "a");
    component_storage const storage = hpx::new_<component_storage>(here);
    store(a, storage);

    storage_checkpoint c =
        hpx::get_ptr<storage_server>(storage.get_id()).get()->take_checkpoint();
    HPX_TEST_EQ(c.components.size(), std::size_t(1));

    // A format this version doesn't know
    storage_checkpoint newer = c;
    newer.version = storage_checkpoint::current_version + 1;
    HPX_TEST(fails_with(hpx::error::bad_parameter,
        [&]() { hpx::new_<storage_server>(here, HPX_MOVE(newer)).get(); }));

    // A type nobody can create
    storage_checkpoint unknown = c;
    unknown.components.front().type_name = "no_such_component_type";
    component_storage const restored(
        hpx::new_<storage_server>(here, HPX_MOVE(unknown)));
    HPX_TEST(fails_with(
        hpx::error::bad_parameter, [&]() { restored.bind_restored().get(); }));

    // It can be tried again once the type is known: nothing was bound.
    HPX_TEST(fails_with(
        hpx::error::bad_parameter, [&]() { restored.bind_restored().get(); }));
    HPX_TEST_EQ(restored.size(hpx::launch::sync), std::size_t(0));

    recreate(a);
}

// A translation has to fit: a managed reference needs a managed id. Nothing
// is bound until all of them do. A restored storage can't be saved before.
void test_translations(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const storage = hpx::new_<component_storage>(here);
    hpx::id_type const plain = hpx::new_<plain_server>(there).get();
    hpx::id_type const a = make_node(here, "a");
    refer(a, {plain});
    store(a, storage);

    hpx::util::checkpoint const saved =
        hpx::util::save_checkpoint(hpx::launch::sync, storage);

    // The restored components would be missing from a checkpoint
    component_storage const restored = restore(saved);
    HPX_TEST(fails_with(hpx::error::invalid_status,
        [&]() { hpx::util::save_checkpoint(hpx::launch::sync, restored); }));

    // Not a valid id, and an unmanaged one for a managed reference. The
    // checkpoint has to be restored again after a failure.
    for (hpx::id_type const& wrong : {hpx::id_type(), hpx::unmanaged(plain)})
    {
        component_storage const attempt = restore(saved);
        HPX_TEST(fails_with(hpx::error::bad_parameter,
            [&]() { attempt.bind_restored(translation(plain, wrong)).get(); }));
        HPX_TEST_EQ(attempt.size(hpx::launch::sync), std::size_t(0));
    }

    // Restored together with a storage that needs no translation: that one
    // must not bind its components either. Its component refers to itself, a
    // bound copy would keep itself alive.
    {
        component_storage const other = hpx::new_<component_storage>(here);
        hpx::id_type const b = make_node(here, "b");
        refer(b, {b});
        store(b, other);
        hpx::util::checkpoint const saved_other =
            hpx::util::save_checkpoint(hpx::launch::sync, other);

        std::vector<component_storage> const attempt{
            restore(saved_other), restore(saved)};
        HPX_TEST(fails_with(hpx::error::bad_parameter, [&]() {
            hpx::components::bind_restored(
                attempt, translation(plain, hpx::unmanaged(plain)))
                .get();
        }));
        HPX_TEST_EQ(attempt[0].size(hpx::launch::sync), std::size_t(0));
        HPX_TEST_EQ(attempt[1].size(hpx::launch::sync), std::size_t(0));
        recreate(b);
        refer(b, {});
    }

    restored_ids const ids =
        restored.bind_restored(translation(plain, plain)).get();
    HPX_TEST_EQ(ids.size(), std::size_t(1));
    hpx::id_type const ra = restored_of(ids, a);
    recreate(ra);
    check_refs(ra, {plain});

    // Bound, it can be saved
    HPX_TEST_EQ(restored.size(hpx::launch::sync), std::size_t(0));
    hpx::util::save_checkpoint(hpx::launch::sync, restored);

    refer(ra, {});
    recreate(a);
    refer(a, {});
}

// Restored together, a component saved with both checkpoints is restored from
// the first one. Its copy in the other one isn't checked: here it refers to a
// component that can't be saved, and that has no translation.
void test_discarded_copy(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const first = hpx::new_<component_storage>(here);
    component_storage const second = hpx::new_<component_storage>(here);

    hpx::id_type const plain = hpx::new_<plain_server>(there).get();
    hpx::id_type const living = make_node(there, "living");
    hpx::id_type const a = make_node(here, "a");
    hpx::id_type const b = make_node(here, "b");

    // The second checkpoint has the older state of the living component
    refer(living, {plain});
    refer(b, {living});
    store(b, second);
    hpx::util::checkpoint const saved_second =
        hpx::util::save_checkpoint(hpx::launch::sync, second);

    refer(living, {});
    refer(a, {living});
    store(a, first);
    hpx::util::checkpoint const saved_first =
        hpx::util::save_checkpoint(hpx::launch::sync, first);

    // On its own, the second one needs a translation
    HPX_TEST(fails_with(hpx::error::bad_parameter,
        [&]() { restore(saved_second).bind_restored().get(); }));

    std::vector<component_storage> const restored{
        restore(saved_first), restore(saved_second)};
    restored_ids const ids = hpx::components::bind_restored(restored).get();
    HPX_TEST_EQ(ids.size(), std::size_t(3));

    hpx::id_type const ra = restored_of(ids, a);
    hpx::id_type const rb = restored_of(ids, b);
    hpx::id_type const rliving = restored_of(ids, living);
    for (hpx::id_type const& id : {ra, rb, rliving})
    {
        recreate(id);
    }
    check_refs(ra, {rliving});
    check_refs(rb, {rliving});
    check_refs(rliving, {});

    refer(ra, {});
    refer(rb, {});
    recreate(a);
    refer(a, {});
    recreate(b);
    refer(b, {});
}

// Saves the given storage on this locality
hpx::util::checkpoint save_here(component_storage const& storage)
{
    return hpx::util::save_checkpoint(hpx::launch::sync, storage);
}
HPX_PLAIN_ACTION(save_here, save_here_action)

// A storage on another locality is saved from here: the checkpoint is the
// same as one saved where the storage is, and it can be restored here.
void test_remote(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const storage = hpx::new_<component_storage>(there);

    hpx::id_type const a = make_node(there, "a");
    hpx::id_type const b = make_node(here, "b");
    refer(a, {b, there});
    refer(b, {a});
    store(a, storage);
    store(b, storage);

    hpx::util::checkpoint const saved =
        hpx::util::save_checkpoint(hpx::launch::sync, storage);
    HPX_TEST(saved == save_here_action()(there, storage));

    component_storage const restored = restore(saved);
    restored_ids translations;
    if (here != there)
    {
        translations.add(there, there);
    }
    restored_ids const ids = restored.bind_restored(translations).get();
    HPX_TEST_EQ(ids.size(), std::size_t(2));
    hpx::id_type const ra = restored_of(ids, a);
    hpx::id_type const rb = restored_of(ids, b);
    recreate(ra);
    recreate(rb);
    check_refs(ra, {rb, there});
    check_refs(rb, {ra});
    HPX_TEST_EQ(name_action()(ra), std::string("a"));

    refer(ra, {});
    refer(rb, {});
    recreate(a);
    refer(a, {});
    recreate(b);
    refer(b, {});
}

// A storage on another locality is saved to a file there and restored from
// it there: the file holds what save_checkpoint returns, and the restored
// storage lives on the locality that read the file.
void test_file(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const storage = hpx::new_<component_storage>(there);

    hpx::id_type const a = make_node(there, "a");
    hpx::id_type const b = make_node(here, "b");
    refer(a, {b, there});
    refer(b, {a});
    store(a, storage);
    store(b, storage);

    // All localities of this test run on one machine, so they all see the
    // file under the same absolute path
    std::string const path = (std::filesystem::temp_directory_path() /
        ("restore_storage_" +
            std::to_string(hpx::naming::get_locality_id_from_id(there)) + "_" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) +
            ".ckp"))
                                 .string();

    hpx::util::save_checkpoint_to_file(storage, path).get();
    {
        hpx::util::checkpoint from_file;
        std::ifstream in(path, std::ios::binary);
        in >> from_file;
        HPX_TEST(in.good());
        HPX_TEST(from_file ==
            hpx::util::save_checkpoint(hpx::launch::sync, storage));
    }

    component_storage const restored =
        hpx::util::restore_checkpoint_from_file<component_storage>(there, path)
            .get();
    HPX_TEST_EQ(
        hpx::get_colocation_id(hpx::launch::sync, restored.get_id()), there);

    restored_ids translations;
    if (here != there)
    {
        translations.add(there, there);
    }
    restored_ids const ids = restored.bind_restored(translations).get();
    HPX_TEST_EQ(ids.size(), std::size_t(2));
    hpx::id_type const ra = restored_of(ids, a);
    hpx::id_type const rb = restored_of(ids, b);
    recreate(ra);
    recreate(rb);
    check_refs(ra, {rb, there});
    check_refs(rb, {ra});
    HPX_TEST_EQ(name_action()(rb), std::string("b"));

    std::filesystem::remove(path);

    refer(ra, {});
    refer(rb, {});
    recreate(a);
    refer(a, {});
    recreate(b);
    refer(b, {});
}

// The saved ids are found without their credits: a managed and an unmanaged
// id of the same component are the same key
// A reference to a locality with an explicit name is translated to the
// locality with that name, unless bind_restored is given a translation
void test_named_localities(hpx::id_type const& here, hpx::id_type const& there)
{
    std::string const name =
        hpx::agas::get_locality_name(hpx::launch::sync, there);
    HPX_TEST(!name.empty());
    if (here == there || name.empty())
    {
        return;
    }

    component_storage const storage = hpx::new_<component_storage>(there);
    hpx::id_type const a = make_node(there, "a");
    refer(a, {there, here});
    store(a, storage);

    hpx::util::checkpoint const saved =
        hpx::util::save_checkpoint(hpx::launch::sync, storage);

    // Without any translation: test_restore needs one for this locality
    {
        component_storage const restored = restore(saved);
        restored_ids const ids = restored.bind_restored().get();
        hpx::id_type const ra = restored_of(ids, a);
        recreate(ra);
        check_refs(ra, {hpx::find_locality(name), here});
        HPX_TEST(stripped(refs_action()(ra).at(0)) == stripped(there));
    }

    // A translation that is given wins over the name
    {
        component_storage const restored = restore(saved);
        restored_ids translations;
        translations.add(there, here);
        restored_ids const ids = restored.bind_restored(translations).get();
        hpx::id_type const ra = restored_of(ids, a);
        recreate(ra);
        check_refs(ra, {here, here});
    }

    recreate(a);
}

void test_abort_group(hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const first = hpx::new_<component_storage>(here);
    component_storage const second = hpx::new_<component_storage>(there);

    hpx::id_type const a = make_node(here, "a");
    hpx::id_type const b = make_node(there, "b");
    refer(a, {a});
    refer(b, {a, b});
    store(a, first);
    store(b, second);

    hpx::util::checkpoint const saved_first =
        hpx::util::save_checkpoint(hpx::launch::sync, first);
    hpx::util::checkpoint const saved_second =
        hpx::util::save_checkpoint(hpx::launch::sync, second);

    std::vector<component_storage> const attempt{restore(saved_first),
        here == there ? restore(saved_second) :
                        restore_on_locality(second, there)};

    // Stored after the checkpoint was loaded into the first storage: the
    // failed restore must leave it alone.
    hpx::id_type const extra = make_node(here, "extra");
    store(extra, attempt[0]);

    // The second storage's bind_restored throws. With two localities the
    // first storage commits its entries, which the abort has to release.
    if (here == there)
    {
        install_restore_hook_action()(here, 2);
    }
    else
    {
        install_restore_hook_action()(here, 0);
        install_restore_hook_action()(there, 1);
    }

    bool caught = false;
    std::string message;
    try
    {
        hpx::components::bind_restored(attempt).get();
    }
    catch (std::exception const& e)
    {
        caught = true;
        message = e.what();
    }
    install_restore_hook_action()(here, 0);
    install_restore_hook_action()(there, 0);
    HPX_TEST(caught);
    HPX_TEST_NEQ(message.find("restore hook"), std::string::npos);

    wait_until_stored(attempt[0], 1);
    wait_until_stored(attempt[1], 0);

    // The independently stored component survived the abort.
    recreate(extra);
    HPX_TEST_EQ(name_action()(extra), std::string("extra"));

    std::vector<component_storage> const restored{restore(saved_first),
        here == there ? restore(saved_second) :
                        restore_on_locality(second, there)};
    restored_ids const ids = hpx::components::bind_restored(restored).get();
    HPX_TEST_EQ(ids.size(), std::size_t(2));
    hpx::id_type const ra = restored_of(ids, a);
    hpx::id_type const rb = restored_of(ids, b);
    recreate(ra);
    recreate(rb);
    check_refs(ra, {ra});
    check_refs(rb, {ra, rb});

    refer(ra, {});
    refer(rb, {});
    recreate(a);
    refer(a, {});
    recreate(b);
    refer(b, {});
}

void test_abort_missing_translation(
    hpx::id_type const& here, hpx::id_type const& there)
{
    component_storage const first = hpx::new_<component_storage>(here);
    component_storage const second = hpx::new_<component_storage>(there);

    hpx::id_type const plain = hpx::new_<plain_server>(here).get();
    hpx::id_type const a = make_node(here, "a");
    hpx::id_type const b = make_node(there, "b");
    refer(a, {plain, b});
    refer(b, {a});
    store(a, first);
    store(b, second);

    hpx::util::checkpoint const saved_first =
        hpx::util::save_checkpoint(hpx::launch::sync, first);
    hpx::util::checkpoint const saved_second =
        hpx::util::save_checkpoint(hpx::launch::sync, second);

    std::vector<component_storage> const attempt{restore(saved_first),
        here == there ? restore(saved_second) :
                        restore_on_locality(second, there)};

    bool caught = false;
    try
    {
        hpx::components::bind_restored(attempt).get();
    }
    catch (hpx::exception const& e)
    {
        caught = e.get_error() == hpx::error::bad_parameter;
    }
    HPX_TEST(caught);

    wait_until_stored(attempt[0], 0);
    wait_until_stored(attempt[1], 0);
}

void test_restored_ids(hpx::id_type const& here)
{
    hpx::id_type const a = make_node(here, "a");
    hpx::id_type const b = make_node(here, "b");

    restored_ids ids;
    HPX_TEST(ids.empty());
    HPX_TEST(!ids.find(a));
    ids.add(hpx::unmanaged(a), b);
    HPX_TEST(ids.contains(a));
    HPX_TEST(ids.contains(a.get_gid()));
    HPX_TEST(ids.find(a) == b);
    HPX_TEST(ids.find(hpx::unmanaged(a)) == b);

    // Adding again replaces
    ids.add(a, a);
    HPX_TEST_EQ(ids.size(), std::size_t(1));
    HPX_TEST(ids.find(a) == a);

    // Merging keeps what is there already
    restored_ids other;
    other.add(a, b);
    other.add(b, b);
    ids.merge(HPX_MOVE(other));
    HPX_TEST_EQ(ids.size(), std::size_t(2));
    HPX_TEST(ids.find(a) == a);
    HPX_TEST(ids.find(b) == b);

    ids.clear();
    HPX_TEST(ids.empty());
}

int hpx_main()
{
    hpx::id_type const here = hpx::find_here();
    for (hpx::id_type const& there : hpx::find_all_localities())
    {
        test_restore(here, there);
        test_restore_together(here, there);
        test_translations(here, there);
        test_discarded_copy(here, there);
        test_remote(here, there);
        test_file(here, there);
        test_named_localities(here, there);
        test_abort_group(here, there);
        test_abort_missing_translation(here, there);
    }
    test_refused(here);
    test_restored_ids(here);
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    // Each locality is named after the number it is started with: localities
    // that are started together with the same command line (by mpirun, for
    // instance) can't be told apart otherwise. hpx.locality holds that number,
    // from --hpx:node (see hpxrun.py) or from the parcelport's rank (GASNet,
    // LCI, LCW, MPI), and is expanded when the name is read.
    hpx::init_params params;
    params.cfg = {"hpx.locality_name!=node$[hpx.locality]"};
    HPX_TEST_EQ(hpx::init(argc, argv, params), 0);
    return hpx::util::report_errors();
}
#endif
