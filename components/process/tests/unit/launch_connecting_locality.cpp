//  Copyright (c) 2026 The STE||AR-Group
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// This test verifies that hpx::components::process::launch_connecting_locality
// can be used to launch a new locality that connects back to this (bootstrap)
// locality, and that it is properly removed from AGAS again once it
// disconnects. It also checks that an additional argument that would change
// the name the new locality reports its id under is refused, and that a
// process that ends before it has connected, or that refuses its command line,
// fails the launch.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/testing.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

int hpx_main(hpx::program_options::variables_map& vm)
{
    namespace process = hpx::components::process;
    namespace fs = hpx::filesystem;

    // find where the HPX core libraries are located
    fs::path base_dir = hpx::util::find_prefix();
    base_dir /= "bin";

    fs::path exe =
        base_dir / "worker_connecting_locality" HPX_EXECUTABLE_EXTENSION;

    if (vm.count("launch"))
        exe = vm["launch"].as<std::string>();

    auto const launch =
        process::detail::prepare_connecting_locality(fs::to_string(exe), {},
            {"hpx_parcel_server_port=1234", "HPX_PARCEL_SERVER_PORT=5678",
                "hpx_parcel_server_port_extra=keep"},
            std::nullopt);
    HPX_TEST_EQ(std::ranges::count(launch.env, "HPX_PARCEL_SERVER_PORT=0"), 1);
    HPX_TEST_EQ(
        std::ranges::count(launch.env, "HPX_PARCEL_SERVER_PORT=5678"), 0);
    HPX_TEST_EQ(
        std::ranges::count(launch.env, "hpx_parcel_server_port_extra=keep"), 1);
#if defined(HPX_WINDOWS)
    HPX_TEST_EQ(
        std::ranges::count(launch.env, "hpx_parcel_server_port=1234"), 0);
#else
    HPX_TEST_EQ(
        std::ranges::count(launch.env, "hpx_parcel_server_port=1234"), 1);
#endif

    // With just one spelling in outer_env, the overlay leaves it in place.
    // Only the launcher-managed replacement can remove it on Windows.
    auto const single_port = process::detail::prepare_connecting_locality(
        fs::to_string(exe), {}, {"hpx_parcel_server_port=1234"}, std::nullopt);
    HPX_TEST_EQ(
        std::ranges::count(single_port.env, "HPX_PARCEL_SERVER_PORT=0"), 1);
#if defined(HPX_WINDOWS)
    HPX_TEST_EQ(
        std::ranges::count(single_port.env, "hpx_parcel_server_port=1234"), 0);
#else
    HPX_TEST_EQ(
        std::ranges::count(single_port.env, "hpx_parcel_server_port=1234"), 1);
#endif

    auto const remote = process::detail::prepare_connecting_locality_on_host(
        "127.0.0.1", "/bin/worker", {},
        {"hpx_parcel_server_address=unused", "FOO=upper", "foo=lower"});
    HPX_TEST_EQ(std::ranges::count(remote.env, "FOO=upper"), 1);
    HPX_TEST_EQ(std::ranges::count(remote.env, "foo=lower"), 1);
    HPX_TEST(std::ranges::any_of(remote.env, [](auto const& entry) {
        return entry.starts_with("HPX_PARCEL_SERVER_ADDRESS=");
    }));

    std::size_t const before = hpx::find_all_localities().size();

    // An argument that would change the name under which the new locality
    // reports its id is refused, before anything is started.
    {
        bool refused = false;
        try
        {
            process::launch_connecting_locality(hpx::filesystem::to_string(exe),
                {"--hpx:ini=hpx.on_startup.wait_on_latch=another_launch"});
        }
        catch (hpx::exception const& e)
        {
            refused = e.get_error() == hpx::error::bad_parameter;
        }
        HPX_TEST(refused);
        HPX_TEST_EQ(hpx::find_all_localities().size(), before);
    }

    // A process that ends before it has connected fails the launch, instead
    // of leaving it waiting for an id that never arrives
    {
        bool failed = false;
        try
        {
            process::launch_connecting_locality(hpx::filesystem::to_string(exe),
                {}, {"HPX_TEST_EXIT_BEFORE_CONNECTING=1"});
        }
        catch (hpx::exception const& e)
        {
            failed = e.get_error() == hpx::error::network_error;
        }
        HPX_TEST(failed);
        HPX_TEST_EQ(hpx::find_all_localities().size(), before);
    }

    // A locality that refuses its command line fails the launch as well. It
    // leaves alone, and doesn't end this application.
    {
        bool failed = false;
        try
        {
            process::launch_connecting_locality(
                hpx::filesystem::to_string(exe), {"--unknown=1"});
        }
        catch (hpx::exception const& e)
        {
            failed = e.get_error() == hpx::error::network_error;
        }
        HPX_TEST(failed);
        HPX_TEST_EQ(hpx::find_all_localities().size(), before);
    }

    // Launch the worker as a connecting locality; this blocks (via an
    // internally-managed startup latch) until the worker has connected back.
    process::child c =
        process::launch_connecting_locality(hpx::filesystem::to_string(exe));

    c.wait();
    HPX_TEST(c);

    // the launched executable has connected back as a new locality: the
    // launch returned its id. (Counting the localities here would race with
    // the worker, which disconnects right after it has sent its id.)
    hpx::id_type const worker = c.locality(hpx::launch::sync);
    HPX_TEST_NEQ(worker, hpx::invalid_id);
    HPX_TEST_NEQ(worker, hpx::find_here());

    // wait for the worker to exit, it disconnects and returns 0
    int const exit_code = c.wait_for_exit(hpx::launch::sync);
    HPX_TEST_EQ(exit_code, 0);

    // disconnect() on the worker side deregisters it from AGAS, but that is
    // not synchronously reflected here, so poll (bounded) until it is.
    for (std::size_t i = 0; i != 100; ++i)
    {
        if (hpx::find_all_localities().size() == before)
            break;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    HPX_TEST_EQ(hpx::find_all_localities().size(), before);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("launch,l", value<std::string>(),
        "the worker executable that will be launched and connect back");

    std::vector<std::string> const cfg = {
        "hpx.expect_connecting_localities!=1"};

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}

#endif
