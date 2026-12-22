//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Verify that a reference to a locality with an explicit name
// (hpx.locality_name) is restored as a reference to the locality with that
// name in another run of the application, also if it has another number
// there. The first run connects a worker named "model", which becomes
// locality 1, saves a storage whose component refers to it, and launches a
// second run of this executable. That one connects an unnamed worker first,
// which becomes locality 1, then "model", which becomes locality 2, and
// restores the storage without any translations: the reference has to be to
// locality 2 now. The number alone would have made it one to locality 1.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/component_storage.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/checkpoint.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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

    node_server(node_server const& rhs)
      : base_type(rhs)
      , refs_(rhs.refs_)
    {
    }
    node_server(node_server&& rhs) noexcept
      : refs_(HPX_MOVE(rhs.refs_))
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

    // The ids it refers to are saved with it
    template <typename Archive>
    void serialize(Archive& ar, unsigned)
    {
        ar & refs_;
    }

private:
    std::vector<hpx::id_type> refs_;
};

using node_type = hpx::components::component<node_server>;
HPX_REGISTER_COMPONENT(node_type, node_server)

using refer_to_action = node_server::refer_to_action;
HPX_REGISTER_ACTION(refer_to_action)
using refs_action = node_server::refs_action;
HPX_REGISTER_ACTION(refs_action)

///////////////////////////////////////////////////////////////////////////////
// Worker side: runs until it is asked to leave
std::atomic<bool> leave_now(false);

void leave()
{
    leave_now.store(true, std::memory_order_release);
}
HPX_PLAIN_ACTION(leave, leave_action)

int worker_main(int, char**)
{
    while (!leave_now.load(std::memory_order_acquire))
    {
        hpx::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return hpx::disconnect();
}

///////////////////////////////////////////////////////////////////////////////
namespace process = hpx::components::process;

using hpx::components::component_storage;
using hpx::components::server::restored_ids;

// The environment variable that makes this executable run as a worker
constexpr char const* worker_variable = "HPX_TEST_NAMED_LOCALITY_WORKER";

// Given to the second run: the file to restore the checkpoint from
constexpr char const* restore_option = "restore-from";

// The second run listens on a port of its own, the first one still runs
constexpr char const* second_run_address = "127.0.0.1:7920";

hpx::naming::gid_type stripped(hpx::id_type const& id)
{
    return hpx::naming::detail::get_stripped_gid(id.get_gid());
}

// Launches this executable as a worker locality with the given name (none if
// empty), returns the process and the id of the new locality (invalid if it
// didn't connect)
std::pair<process::child, hpx::id_type> launch_worker(
    std::string const& name, std::uint64_t spawn_id)
{
    std::vector<std::string> args = {"--hpx:threads=2"};
    if (!name.empty())
    {
        args.push_back("--hpx:ini=hpx.locality_name=" + name);
    }

    // (HPX_LOCALITY_NAME of the environment must not name the worker)
    process::child worker = process::launch_connecting_locality(
        hpx::launch::async, hpx::util::get_executable_filename(), args,
        {std::string(worker_variable) + "=1", "HPX_LOCALITY_NAME="}, spawn_id);

    hpx::id_type id;
    try
    {
        id = worker.locality(hpx::launch::sync);
    }
    catch (hpx::exception const& e)
    {
        HPX_TEST_MSG(false, std::string("worker didn't connect: ") + e.what());
    }
    return std::make_pair(std::move(worker), id);
}

void dismiss(process::child& worker, hpx::id_type const& id)
{
    if (id)
    {
        hpx::post(leave_action(), id);
        worker.wait();
    }
}

///////////////////////////////////////////////////////////////////////////////
// The first run: saves a storage that refers to the worker "model" to a file,
// and lets a second run restore it
void save_and_launch()
{
    auto [model, model_id] = launch_worker("model", 1);
    if (!model_id)
    {
        return;
    }
    HPX_TEST_EQ(hpx::naming::get_locality_id_from_id(model_id), 1u);

    hpx::id_type const here = hpx::find_here();
    component_storage const storage = hpx::new_<component_storage>(here);
    hpx::id_type const a = hpx::new_<node_server>(here).get();
    refer_to_action()(a, std::vector<hpx::id_type>{model_id, here});
    hpx::components::migrate_to_storage<node_server>(a, storage.get_id()).get();

    hpx::util::checkpoint const saved =
        hpx::util::save_checkpoint(hpx::launch::sync, storage);
    dismiss(model, model_id);

    // A name of its own, as tests may run at the same time
    std::filesystem::path const file = std::filesystem::temp_directory_path() /
        ("restore_storage_named_locality_" +
            std::to_string(
                std::chrono::steady_clock::now().time_since_epoch().count()) +
            ".checkpoint");
    {
        std::ofstream out(file, std::ios::binary);
        out << saved;
        HPX_TEST(out.good());
    }

    // The second run is an application of its own, it doesn't connect to
    // this one. It reports its result through its exit code.
    std::string const self = hpx::util::get_executable_filename();
    process::child second = process::execute(here, process::run_exe(self),
        process::set_args(std::vector<std::string>{self,
            "--" + std::string(restore_option) + "=" + file.string(),
            "--hpx:threads=2", "--hpx:hpx=" + std::string(second_run_address),
            "--hpx:agas=" + std::string(second_run_address),
            "--hpx:ini=hpx.parcel.tcp.priority=1000",
            "--hpx:ini=hpx.parcel.bootstrap=tcp"}),
        process::inherit_env(), process::throw_on_error());
    second.wait();
    HPX_TEST_EQ(second.wait_for_exit(hpx::launch::sync), 0);

    std::filesystem::remove(file);
    hpx::components::migrate_from_storage<node_server>(a).get();
}

// Restores the storage in the given file and checks that its component refers
// to the locality named "model" and to the console
void check_restored(std::string const& file, hpx::id_type const& unnamed_id,
    hpx::id_type const& model_id)
{
    // The saved number of "model" is the unnamed worker's here
    HPX_TEST_EQ(hpx::naming::get_locality_id_from_id(unnamed_id), 1u);
    HPX_TEST_NEQ(hpx::naming::get_locality_id_from_id(model_id), 1u);

    hpx::util::checkpoint saved;
    {
        std::ifstream in(file, std::ios::binary);
        in >> saved;
        HPX_TEST(!in.fail());
    }

    component_storage restored;
    hpx::util::restore_checkpoint(saved, restored);

    // Neither "model" nor the console need a translation
    restored_ids const ids = restored.bind_restored().get();
    HPX_TEST_EQ(ids.size(), std::size_t(1));
    for (auto const& [saved_id, id] : ids)
    {
        hpx::components::migrate_from_storage<node_server>(id).get();

        std::vector<hpx::id_type> const refs = refs_action()(id);
        HPX_TEST_EQ(refs.size(), std::size_t(2));
        if (refs.size() == 2)
        {
            HPX_TEST(stripped(refs[0]) == stripped(model_id));
            HPX_TEST(stripped(refs[0]) != stripped(unnamed_id));
            HPX_TEST(stripped(refs[1]) == stripped(hpx::find_here()));
        }
    }
}

// The second run: "model" has another number here, the reference is
// translated by the name. The workers are sent away also if the checks fail,
// otherwise neither run would end.
void restore_from(std::string const& file)
{
    auto [unnamed, unnamed_id] = launch_worker("", 1);
    auto [model, model_id] = launch_worker("model", 2);
    if (unnamed_id && model_id)
    {
        try
        {
            check_restored(file, unnamed_id, model_id);
        }
        catch (hpx::exception const& e)
        {
            HPX_TEST_MSG(false, std::string("restoring failed: ") + e.what());
        }
    }

    dismiss(model, model_id);
    dismiss(unnamed, unnamed_id);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count(restore_option) != 0)
    {
        restore_from(vm[restore_option].as<std::string>());
    }
    else
    {
        save_and_launch();
    }
    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::init_params init_args;

    if (std::getenv(worker_variable) != nullptr)
    {
        // connect to the running test as another locality
        init_args.mode = hpx::runtime_mode::connect;
        init_args.cfg = {"hpx.run_hpx_main!=1"};
        return hpx::init(&worker_main, argc, argv, init_args);
    }

    hpx::program_options::options_description desc(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc.add_options()(restore_option,
        hpx::program_options::value<std::string>(),
        "restore the checkpoint in the given file and check it (used by the "
        "test when it launches its second run)");

    init_args.desc_cmdline = desc;
    init_args.cfg = {"hpx.expect_connecting_localities!=1"};
    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
