//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A locality that is reachable on several networks is given a list of
// addresses (--hpx:hpx=address1,address2). This test runs as such a locality,
// launches another one with launch_connecting_locality (which hands it the
// same list, as the address of AGAS and as its own), and sends parcels both
// ways. The list is given with --addresses, 'public' in it stands for the
// address the name of this host resolves to.
//
// With --addresses=192.0.2.1,127.0.0.1 the first address is one that can't be
// reached (TEST-NET-1, RFC 5737): the launched locality has to reach the
// test, and the test the launched locality, through the second one. Trying
// the addresses one after the other would wait for the first one to time out
// (about two minutes on Linux) each time a connection is made; trying them at
// the same time takes no longer than reaching the second one directly. The
// test fails if launching the locality or the traffic takes longer than
// --max-seconds.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/lcos.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/asio.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/testing.hpp>

#include <hpx/agas/addressing_service.hpp>

#include "multiple_addresses.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {

    double seconds_since(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start)
            .count();
    }

    // The TCP address the given locality advertises through AGAS, as it is
    // printed: "address1,address2:port"
    std::string advertised_address(hpx::id_type const& id)
    {
        hpx::error_code ec;
        auto const endpoints =
            hpx::naming::get_agas_client().resolve_locality(id.get_gid(), ec);
        HPX_TEST(!ec);
        HPX_TEST(endpoints);
        if (!endpoints)
            return {};

        auto const it = endpoints->find("tcp");
        HPX_TEST(it != endpoints->end());
        if (it == endpoints->end())
            return {};

        std::ostringstream os;
        os << it->second;
        return os.str();
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    namespace process = hpx::components::process;
    namespace fs = hpx::filesystem;

    double const max_seconds = vm["max-seconds"].as<double>();

    // the list this locality was given, after host names were mapped to
    // their addresses
    std::string const addresses =
        hpx::get_config_entry("hpx.parcel.address", "");
    std::cout << "this locality's addresses: " << addresses << std::endl;
    HPX_TEST_NEQ(addresses.find(','), std::string::npos);

    // it advertises all of them (with the port it listens on)
    hpx::id_type const here = hpx::find_here();
    std::string const advertised_here = advertised_address(here);
    std::cout << "advertised: " << advertised_here << std::endl;
    HPX_TEST(advertised_here.starts_with(addresses + ":"));

    // the launched locality waits on this until the test is done with it
    hpx::distributed::latch done(2);
    done.register_as(multiple_addresses_done);

    fs::path exe = hpx::util::find_prefix();
    exe /= "bin";
    exe /= "multiple_addresses_worker" HPX_EXECUTABLE_EXTENSION;
    if (vm.count("launch"))
        exe = vm["launch"].as<std::string>();

    // Launch a locality that connects to this one: it gets this locality's
    // list as the address of AGAS and as its own. Its boot connects to AGAS
    // through the list, and this locality connects back to it through the
    // list it advertises.
    auto start = std::chrono::steady_clock::now();
    process::child c = process::launch_connecting_locality(
        hpx::filesystem::to_string(exe), {"--hpx:threads=2"});
    c.wait();
    HPX_TEST(c);

    double const launch_time = seconds_since(start);
    std::cout << "launching the locality took " << launch_time << " s"
              << std::endl;
    HPX_TEST_LT(launch_time, max_seconds);

    std::vector<hpx::id_type> const localities = hpx::find_all_localities();
    HPX_TEST_EQ(localities.size(), std::size_t(2));

    hpx::id_type launched;
    for (hpx::id_type const& id : localities)
    {
        if (id != here)
            launched = id;
    }
    HPX_TEST(launched != hpx::invalid_id);

    // The launched locality advertises the same list, with the port the
    // operating system chose for it
    std::string const advertised_launched = advertised_address(launched);
    std::cout << "the launched locality advertises: " << advertised_launched
              << std::endl;
    HPX_TEST(advertised_launched.starts_with(addresses + ":"));
    HPX_TEST(!advertised_launched.ends_with(":0"));

    // Parcels both ways: the launched locality calls back to this one, and a
    // larger message
    start = std::chrono::steady_clock::now();

    std::uint32_t const launched_id =
        hpx::naming::get_locality_id_from_id(launched);
    for (int i = 0; i != 10; ++i)
    {
        HPX_TEST_EQ(
            hpx::async<multiple_addresses_locality_id_action>(launched).get(),
            launched_id);
        HPX_TEST_EQ(
            hpx::async<multiple_addresses_call_back_action>(launched, here)
                .get(),
            hpx::get_locality_id());
    }

    std::vector<double> const values(1 << 20, 1.0);
    HPX_TEST_EQ(
        hpx::async<multiple_addresses_sum_action>(launched, values).get(),
        static_cast<double>(values.size()));

    double const traffic_time = seconds_since(start);
    std::cout << "the parcels took " << traffic_time << " s" << std::endl;
    HPX_TEST_LT(traffic_time, max_seconds);

    // let the launched locality go, it disconnects and exits
    done.arrive_and_wait();

    int const exit_code = c.wait_for_exit(hpx::launch::sync);
    HPX_TEST_EQ(exit_code, 0);

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "usage: " HPX_APPLICATION_STRING " [options]");

    // clang-format off
    desc_commandline.add_options()
        ("addresses", value<std::string>(),
         "the addresses of this locality, 'public' stands for the address of "
         "this host")
        ("max-seconds", value<double>()->default_value(30.0),
         "the longest launching the locality and the traffic may take")
        ("launch", value<std::string>(),
         "the executable to launch as another locality");
    // clang-format on

    // The addresses are this locality's: they are given to HPX with
    // --hpx:hpx, before the runtime starts.
    std::vector<std::string> args(argv, argv + argc);
    for (std::string const& arg : std::vector<std::string>(args))
    {
        std::string const option = "--addresses=";
        if (!arg.starts_with(option))
            continue;

        std::vector<std::string> list =
            hpx::util::split_address_list(arg.substr(option.size()));
        for (std::string& address : list)
        {
            if (address == "public")
                address = hpx::util::resolve_public_ip_address();
        }
        args.push_back("--hpx:hpx=" + hpx::util::join_address_list(list));
    }
    args.emplace_back("--hpx:expect-connecting-localities");

    std::vector<char*> new_argv;
    for (std::string& arg : args)
        new_argv.push_back(arg.data());
    new_argv.push_back(nullptr);

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;

    HPX_TEST_EQ(
        hpx::init(static_cast<int>(args.size()), new_argv.data(), init_args),
        0);
    return hpx::util::report_errors();
}
#endif
