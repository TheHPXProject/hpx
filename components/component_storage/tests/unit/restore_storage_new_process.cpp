//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that a checkpoint of a component storage can be restored by another
// run of the application. This test saves a storage to a file, then launches
// a separate application that restores the file and checks what it finds:
// the same source, built with HPX_TEST_RESTORER (see CMakeLists.txt). The new
// run knows nothing of the ids of the old one: it allocates ids from the start
// again, so the saved ids may name other objects there. It also registers one
// more component type, so the saved types have other numbers there.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/checkpoint.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
#if defined(HPX_TEST_RESTORER)
// The types are numbered in the order they are registered. Registered first,
// this one gets the number that node_server has in the run that saves.
struct extra_server : hpx::components::component_base<extra_server>
{
};

using extra_type = hpx::components::component<extra_server>;
HPX_REGISTER_COMPONENT(extra_type, extra_server)
#endif

///////////////////////////////////////////////////////////////////////////////
// A migratable component that refers to others (as in restore_storage.cpp)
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

///////////////////////////////////////////////////////////////////////////////
namespace process = hpx::components::process;

using hpx::components::component_storage;
using hpx::components::server::restored_ids;

// Given to the launched run: the file to restore the checkpoint from, and the
// number of the type of the saved nodes
constexpr char const* restore_option = "restore-from";
constexpr char const* type_option = "saved-type";

// Given to the first run by CMake: the path of the restorer
constexpr char const* restorer_option = "restorer";

hpx::naming::gid_type stripped(hpx::id_type const& id)
{
    return hpx::naming::detail::get_stripped_gid(id.get_gid());
}

hpx::id_type make_node(std::string const& name)
{
    return hpx::new_<node_server>(hpx::find_here(), name).get();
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

// The names of the nodes the given one refers to, an empty name for anything
// that isn't a node (the locality)
std::vector<std::string> names_of_refs(hpx::id_type const& id)
{
    std::vector<std::string> names;
    for (hpx::id_type const& ref : refs_action()(id))
    {
        bool const is_node = stripped(ref) != stripped(hpx::find_here());
        names.push_back(is_node ? name_action()(ref) : std::string());
    }
    return names;
}

///////////////////////////////////////////////////////////////////////////////
// The nodes the first run creates before it saves the storage, in this order.
// The second run creates as many first (the decoys), so that the ids it
// allocates are likely those the saved components had.
std::vector<std::string> const saved_names = {"a", "b", "shared", "living"};

// The first run: saves a storage to a file, and lets the restorer restore it
void save_and_launch(std::string const& restorer)
{
    component_storage const storage =
        hpx::new_<component_storage>(hpx::find_here());

    hpx::id_type const a = make_node("a");
    hpx::id_type const b = make_node("b");
    hpx::id_type const shared = make_node("shared");
    hpx::id_type const living = make_node("living");

    // The same graph as in restore_storage.cpp's test_restore, on one
    // locality: a living component, references to the same one several
    // times, an unmanaged one, and to the locality.
    hpx::id_type const here = hpx::find_here();
    refer(a, {b, shared, living, here});
    refer(b, {a, shared, hpx::unmanaged(shared), here});
    refer(living, {a, living});
    store(a, storage);
    store(b, storage);
    store(shared, storage);

    hpx::util::checkpoint const saved =
        hpx::util::save_checkpoint(hpx::launch::sync, storage);

    // A name of its own, as tests may run at the same time
    std::filesystem::path const file = std::filesystem::temp_directory_path() /
        ("restore_storage_new_process_" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) +
            ".checkpoint");
    {
        std::ofstream out(file, std::ios::binary);
        out << saved;
        HPX_TEST(out.good());
    }

    // The other run is an application of its own, it doesn't connect to
    // this one. It reports its result through its exit code.
    process::child c = process::execute(here, process::run_exe(restorer),
        process::set_args(std::vector<std::string>{restorer,
            "--" + std::string(restore_option) + "=" + file.string(),
            "--" + std::string(type_option) + "=" +
                std::to_string(
                    hpx::components::get_component_type<node_server>()),
            "--hpx:threads=2"}),
        process::inherit_env(), process::throw_on_error());
    c.wait();
    HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 0);

    std::filesystem::remove(file);

    // break the cycles, otherwise the components are never deleted
    refer(living, {});
    recreate(a);
    refer(a, {});
    recreate(b);
    refer(b, {});
}

// The second run: restores the storage from the file, and checks the
// restored components
void restore_from(std::string const& file, int saved_type)
{
    // The test shows something only if the types have other numbers here
    HPX_TEST_NEQ(
        static_cast<int>(hpx::components::get_component_type<node_server>()),
        saved_type);

    // Ids allocated from the start again, likely the saved ones
    component_storage const decoy_storage =
        hpx::new_<component_storage>(hpx::find_here());
    std::vector<hpx::id_type> decoys;
    for (std::string const& name : saved_names)
    {
        decoys.push_back(make_node("decoy " + name));
    }

    hpx::util::checkpoint saved;
    {
        std::ifstream in(file, std::ios::binary);
        in >> saved;
        HPX_TEST(!in.fail());
    }

    component_storage restored;
    hpx::util::restore_checkpoint(saved, restored);

    // Only the console is referred to, it needs no translation
    restored_ids const ids = restored.bind_restored().get();
    HPX_TEST_EQ(ids.size(), saved_names.size());

    // The test shows something only if saved ids are in use here
    std::size_t in_use = 0;
    for (hpx::id_type const& decoy : decoys)
    {
        in_use += ids.contains(stripped(decoy)) ? 1 : 0;
    }
    HPX_TEST_NEQ(in_use, std::size_t(0));

    // The restored components can be found by their names only, the saved
    // ids mean nothing here
    std::map<std::string, hpx::id_type> nodes;
    for (auto const& [saved_id, id] : ids)
    {
        recreate(id);
        for (hpx::id_type const& decoy : decoys)
        {
            HPX_TEST(stripped(id) != stripped(decoy));
        }
        nodes.emplace(name_action()(id), id);
    }
    HPX_TEST_EQ(nodes.size(), saved_names.size());
    HPX_TEST_EQ(restored.size(hpx::launch::sync), std::size_t(0));
    for (std::string const& name : saved_names)
    {
        if (!nodes.contains(name))
        {
            HPX_TEST_MSG(false, "missing restored node: " + name);
            return;
        }
    }

    // They refer to each other as before, and to this locality
    using names = std::vector<std::string>;
    HPX_TEST(names_of_refs(nodes["a"]) == names({"b", "shared", "living", ""}));
    HPX_TEST(names_of_refs(nodes["b"]) == names({"a", "shared", "shared", ""}));
    HPX_TEST(names_of_refs(nodes["living"]) == names({"a", "living"}));

    // The references are the restored components themselves, managed as
    // before, and the locality is this one
    std::vector<hpx::id_type> const from_b = refs_action()(nodes["b"]);
    HPX_TEST(stripped(from_b.at(0)) == stripped(nodes["a"]));
    HPX_TEST(stripped(from_b.at(1)) == stripped(nodes["shared"]));
    HPX_TEST(stripped(from_b.at(2)) == stripped(nodes["shared"]));
    HPX_TEST(from_b.at(1).get_management_type() ==
        hpx::id_type::management_type::managed);
    HPX_TEST(from_b.at(2).get_management_type() ==
        hpx::id_type::management_type::unmanaged);
    HPX_TEST(stripped(from_b.at(3)) == stripped(hpx::find_here()));

    // The objects that have the saved ids here are unchanged
    for (std::size_t i = 0; i != decoys.size(); ++i)
    {
        HPX_TEST_EQ(name_action()(decoys[i]), "decoy " + saved_names[i]);
        HPX_TEST(refs_action()(decoys[i]).empty());
    }
    HPX_TEST_EQ(decoy_storage.size(hpx::launch::sync), std::size_t(0));

    // break the cycles, otherwise the components are never deleted
    for (std::string const& name : {"a", "b", "living"})
    {
        refer(nodes[name], {});
    }
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count(restore_option) != 0)
    {
        restore_from(
            vm[restore_option].as<std::string>(), vm[type_option].as<int>());
    }
    else
    {
        save_and_launch(vm[restorer_option].as<std::string>());
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()(restore_option,
        hpx::program_options::value<std::string>(),
        "restore the checkpoint in the given file and check it (used by the "
        "test when it launches the restorer)")(type_option,
        hpx::program_options::value<int>()->default_value(-1),
        "the number of the type of the saved nodes in the run that saved "
        "them")(restorer_option, hpx::program_options::value<std::string>(),
        "the path of the application that restores the checkpoint");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc;

    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
