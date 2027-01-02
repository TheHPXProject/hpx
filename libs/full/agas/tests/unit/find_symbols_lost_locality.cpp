//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::agas::find_symbols asks the part of the symbol namespace of every
// locality for the names that match. Asking a locality that is lost meanwhile
// fails with locality_was_disconnected. That must not fail the whole query:
// the names that locality held are gone with it, the others are still
// returned. Before, find_symbols threw the lost locality's error to its
// caller.
//
// The test registers a name on this locality and one on a worker locality,
// kills the worker and asks for the names. That request to the worker can't
// be answered anymore: its send fails, or it stays pending until the worker
// is disconnected. Either way it fails with locality_was_disconnected, and
// the error names the worker (see hpx::parcelset::is_locality_lost_error(
// std::exception_ptr const&, std::uint32_t)), which is checked with a plain
// request to the worker as well.

#define HPX_HAVE_FORCE_NO_CXX_MODULES

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE) && defined(HPX_HAVE_FORCE_DISCONNECT)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace process = hpx::components::process;
namespace fs = hpx::filesystem;

namespace {

    constexpr std::chrono::seconds step_timeout{120};

    // A name starting with /<locality id>/ is held by that locality's part
    // of the symbol namespace.
    std::string const here_name = "/0/find_symbols_lost_locality/here";

    std::string worker_name(hpx::id_type const& worker)
    {
        return "/" +
            std::to_string(hpx::naming::get_locality_id_from_id(worker)) +
            "/find_symbols_lost_locality/worker";
    }

    bool is_known(hpx::id_type const& locality)
    {
        for (hpx::id_type const& id : hpx::find_all_localities())
        {
            if (id == locality)
            {
                return true;
            }
        }
        return false;
    }
}    // namespace

void test_find_symbols_lost_locality(
    hpx::id_type const& worker_locality, process::child& worker)
{
    std::string const pattern = "/*/find_symbols_lost_locality/*";

    HPX_TEST(hpx::agas::register_name(
        hpx::launch::sync, here_name, hpx::find_here()));
    HPX_TEST(hpx::agas::register_name(
        hpx::launch::sync, worker_name(worker_locality), worker_locality));

    // both are found while the worker runs
    HPX_TEST_EQ(hpx::agas::find_symbols(hpx::launch::sync, pattern).size(),
        std::size_t(2));

    // Kill the worker, and wait until it has exited: terminate() returns once
    // the kill is requested, and until the worker has exited it may still
    // answer.
    hpx::future<int> exited = worker.wait_for_exit();
    worker.terminate(hpx::launch::sync);
    // (an exception in exited means the exit couldn't be collected)
    bool const gone =
        exited.wait_for(step_timeout) == hpx::future_status::ready &&
        !exited.has_exception();
    HPX_TEST(gone);
    if (!gone)
    {
        return;
    }

    // The worker is still listed, so it is asked as well. Nothing answers
    // that request anymore: it fails right away if its send fails, else it
    // is pending until the worker is disconnected.
    hpx::future<std::map<std::string, hpx::id_type>> names =
        hpx::agas::find_symbols(pattern);

    // a plain request to the worker, to check the error it fails with
    hpx::future<std::string> name = hpx::get_locality_name(worker_locality);

    // Disconnecting the worker makes a pending request fail with
    // locality_was_disconnected.
    hpx::force_disconnect(worker_locality);
    HPX_TEST(!is_known(worker_locality));

    // The request fails with the error of a lost locality that names the
    // worker, and no other locality.
    bool const failed =
        name.wait_for(step_timeout) == hpx::future_status::ready;
    HPX_TEST(failed);
    if (failed)
    {
        HPX_TEST(name.has_exception());
        if (name.has_exception())
        {
            std::exception_ptr const e = name.get_exception_ptr();
            std::uint32_t const worker_id =
                hpx::naming::get_locality_id_from_id(worker_locality);
            HPX_TEST(hpx::parcelset::is_locality_lost_error(e, worker_id));
            HPX_TEST(!hpx::parcelset::is_locality_lost_error(
                e, hpx::get_locality_id()));
        }
    }

    // The query still has the name held here, the worker's is gone with it
    bool const ready =
        names.wait_for(step_timeout) == hpx::future_status::ready;
    HPX_TEST(ready);
    if (ready)
    {
        bool threw = false;
        try
        {
            auto const found = names.get();
            HPX_TEST_EQ(found.size(), std::size_t(1));
            HPX_TEST(found.contains(here_name));
        }
        catch (hpx::exception const& e)
        {
            threw = true;
            std::cerr << "find_symbols threw: " << e.what() << std::endl;
        }
        HPX_TEST(!threw);
    }

    // and so does a query made afterwards, which doesn't ask the worker
    auto const found = hpx::agas::find_symbols(hpx::launch::sync, pattern);
    HPX_TEST_EQ(found.size(), std::size_t(1));
    HPX_TEST(found.contains(here_name));

    hpx::agas::unregister_name(hpx::launch::sync, here_name);
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    // A failed send is reported to the handler of its parcel instead of being
    // thrown, as in the tests that lose localities on purpose.
    hpx::get_config().tolerate_node_faults(true);

    // find where the HPX core libraries are located
    fs::path base_dir = hpx::util::find_prefix();
    base_dir /= "bin";

    fs::path exe =
        base_dir / "find_symbols_lost_locality_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.contains("launch"))
    {
        exe = vm["launch"].as<std::string>();
    }

    std::cout << "Launching " << exe << std::endl;

    process::child worker = process::launch_connecting_locality(
        fs::to_string(exe), {"--hpx:threads=1"});
    hpx::id_type const worker_locality = worker.locality(hpx::launch::sync);
    HPX_TEST(worker_locality);
    if (!worker_locality)
    {
        worker.terminate(hpx::launch::sync);
        return hpx::finalize();
    }

    test_find_symbols_lost_locality(worker_locality, worker);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("launch,l", value<std::string>(),
         "the process that will be launched and which connects back");
    // clang-format on

    std::vector<std::string> const cfg = {
        // Make sure networking will not be disabled.
        "hpx.expect_connecting_localities!=1"};

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#else

int main(int, char*[])
{
    return 0;
}

#endif
