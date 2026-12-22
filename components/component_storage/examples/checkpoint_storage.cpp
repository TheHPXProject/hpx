//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This example saves a component storage to a file and restores it from
// there. A ring of cells, each referring to the next one, is moved into a
// storage on the last locality. The storage is saved to a file on that
// locality: the checkpoint is taken and written where the storage lives, its
// bytes don't travel. A new storage is then restored from the file, the
// cells in it get new ids and refer to each other as the saved ones did.
//
// Run it with two localities, e.g. with hpxrun.py -l 2. With one locality the
// cells are moved into a storage on this locality, which needs
// --hpx:expect-connecting-localities.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/modules/checkpoint.hpp>

#include <cstddef>
#include <filesystem>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

///////////////////////////////////////////////////////////////////////////////
// A cell holds a value and refers to its neighbor. To be moved into a storage
// and saved with it, a component has to be migratable (migration_support) and
// serializable.
struct cell_server
  : hpx::components::migration_support<
        hpx::components::component_base<cell_server>>
{
    using base_type = hpx::components::migration_support<
        hpx::components::component_base<cell_server>>;

    cell_server() = default;

    explicit cell_server(int value)
      : value_(value)
    {
    }

    // Migration creates the new instance from the de-serialized one
    cell_server(cell_server&& rhs) noexcept
      : value_(rhs.value_)
      , neighbor_(HPX_MOVE(rhs.neighbor_))
    {
    }

    cell_server(cell_server const&) = delete;
    cell_server& operator=(cell_server const&) = delete;
    cell_server& operator=(cell_server&&) = delete;

    ~cell_server() = default;

    void set_neighbor(hpx::id_type neighbor)
    {
        neighbor_ = HPX_MOVE(neighbor);
    }
    HPX_DEFINE_COMPONENT_ACTION(cell_server, set_neighbor, set_neighbor_action)

    hpx::id_type neighbor() const
    {
        return neighbor_;
    }
    HPX_DEFINE_COMPONENT_ACTION(cell_server, neighbor, neighbor_action)

    int value() const
    {
        return value_;
    }
    HPX_DEFINE_COMPONENT_ACTION(cell_server, value, value_action)

    // The id of the neighbor is saved like any other member: the checkpoint
    // records where it is, so that it can be replaced when restoring
    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & value_ & neighbor_;
    }

private:
    int value_ = 0;
    hpx::id_type neighbor_;
};

using cell_type = hpx::components::component<cell_server>;
HPX_REGISTER_COMPONENT(cell_type, cell_server)

using set_neighbor_action = cell_server::set_neighbor_action;
HPX_REGISTER_ACTION_DECLARATION(set_neighbor_action)
HPX_REGISTER_ACTION(set_neighbor_action)
using neighbor_action = cell_server::neighbor_action;
HPX_REGISTER_ACTION_DECLARATION(neighbor_action)
HPX_REGISTER_ACTION(neighbor_action)
using value_action = cell_server::value_action;
HPX_REGISTER_ACTION_DECLARATION(value_action)
HPX_REGISTER_ACTION(value_action)

///////////////////////////////////////////////////////////////////////////////
using hpx::components::component_storage;

// Prints the values of the ring that starts with the given cell, following
// the neighbors until it gets back to that cell
void print_ring(char const* what, hpx::id_type const& first)
{
    std::cout << what << ":";
    hpx::id_type cell = first;
    do
    {
        std::cout << " " << value_action()(cell);
        cell = neighbor_action()(cell);
    } while (cell != first);
    std::cout << "\n";
}

// Removes the given file on the locality this runs on
void remove_file(std::string const& path)
{
    std::filesystem::remove(path);
}
HPX_PLAIN_ACTION(remove_file, remove_file_action)

int hpx_main(hpx::program_options::variables_map& vm)
{
    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    hpx::id_type const there = localities.back();

    // The file is written and read by the last locality: a path that isn't
    // absolute is relative to its working directory
    std::string const path = vm["file"].as<std::string>();

    //[checkpoint_storage_save
    // A ring of cells on the last locality
    std::vector<hpx::id_type> cells;
    for (int value = 1; value <= 4; ++value)
    {
        cells.push_back(hpx::new_<cell_server>(there, value).get());
    }
    for (std::size_t i = 0; i != cells.size(); ++i)
    {
        set_neighbor_action()(cells[i], cells[(i + 1) % cells.size()]);
    }
    print_ring("saved", cells.front());

    // Move the cells into a storage on the same locality, they keep their
    // ids. The storage is saved to a file there.
    component_storage const storage = hpx::new_<component_storage>(there);
    for (hpx::id_type const& cell : cells)
    {
        hpx::components::migrate_to_storage<cell_server>(cell, storage.get_id())
            .get();
    }
    hpx::util::save_checkpoint_to_file(storage, path).get();
    //]

    //[checkpoint_storage_restore
    // A new storage, restored from the file on the last locality. Its cells
    // have no ids yet.
    component_storage const restored =
        hpx::util::restore_checkpoint_from_file<component_storage>(there, path)
            .get();

    // Each restored cell gets a new id, the ids in their data are replaced.
    // The cells refer only to each other here: anything else they referred
    // to, except the console, would have to be given its id in this run.
    hpx::components::server::restored_ids const ids =
        restored.bind_restored().get();

    // Re-create the cells from the restored storage
    for (auto const& [saved, id] : ids)
    {
        hpx::components::migrate_from_storage<cell_server>(id).get();
    }

    // The restored cell that stands for the first saved one
    hpx::id_type const first = ids.find(cells.front());
    //]

    // The restored ring holds the same values
    print_ring("restored", first);

    // The saved cells weren't touched, they can be re-created as well
    for (hpx::id_type const& cell : cells)
    {
        hpx::components::migrate_from_storage<cell_server>(cell).get();
    }
    print_ring("saved again", cells.front());

    // The file was written by the last locality, it is removed there
    remove_file_action()(there, path);

    // Each ring keeps itself alive, its cells refer to each other: the rings
    // are broken, so that the cells are deleted
    for (hpx::id_type const& cell : cells)
    {
        set_neighbor_action()(cell, hpx::invalid_id);
    }
    for (auto const& [saved, id] : ids)
    {
        set_neighbor_action()(id, hpx::invalid_id);
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc(
        "Usage: checkpoint_storage [options]");
    desc.add_options()("file",
        hpx::program_options::value<std::string>()->default_value(
            (std::filesystem::temp_directory_path() / "checkpoint_storage.ckp")
                .string()),
        "the file the storage is saved to, on the last locality");

    hpx::init_params params;
    params.desc_cmdline = desc;
    return hpx::init(argc, argv, params);
}
#endif
