//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Launches a new locality through on_host("localhost"), which connects back to
// this one and uses a component here (the same program as launch_process.cpp
// launches). This runs with a launcher that needs nothing but a shell, and with
// ssh if this machine accepts connections from itself without a password.

#include <hpx/config.hpp>
#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/testing.hpp>

#include "components/launch_process_test_server.hpp"

#include <chrono>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace process = hpx::components::process;

// the disconnect isn't visible here at once
bool wait_for_localities(std::size_t expected)
{
    for (int i = 0; i != 200; ++i)
    {
        if (hpx::find_all_localities().size() == expected)
            return true;
        hpx::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

void test_launch(process::remote_launcher const& launcher,
    std::string const& exe, std::string const& name)
{
    hpx::components::client<launch_process::test_server> t =
        hpx::new_<launch_process::test_server>(hpx::find_here());
    HPX_TEST_EQ(hpx::async(launch_process_get_message_action(), t).get(),
        std::string("initialized"));
    t.register_as(name);

    process::child c = process::launch_connecting_locality(
        process::on_host("localhost", launcher), exe,
        {"--exit_code=42", "--component=" + name, "--set_message=it's here",
            "--hpx:threads=1"});

    // it has connected, and disconnects once it has set the message
    HPX_TEST_EQ(hpx::find_all_localities().size(), std::size_t(2));

    // its id is known, although the launcher only runs it
    hpx::id_type const launched = c.locality(hpx::launch::sync);
    HPX_TEST(launched);
    HPX_TEST_NEQ(launched, hpx::find_here());
    HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 42);
    HPX_TEST_EQ(hpx::async(launch_process_get_message_action(), t).get(),
        std::string("it's here"));
    HPX_TEST(wait_for_localities(1));
}

// the launcher ends, but the locality is started nevertheless
void test_late_locality(std::string const& exe)
{
    hpx::components::client<launch_process::test_server> t =
        hpx::new_<launch_process::test_server>(hpx::find_here());
    t.register_as("test_server_late");

    HPX_TEST_THROW(
        process::launch_connecting_locality(
            process::on_host("localhost",
                process::launcher_command({"/bin/sh", "-c",
                    R"((sleep 1; exec /bin/sh -c "$1") & exit 5)", "{host}"})),
            exe, {"--component=test_server_late"}),
        hpx::exception);

    // it finds what it waits for, and disconnects
    HPX_TEST(wait_for_localities(2));
    HPX_TEST(wait_for_localities(1));
    HPX_TEST_EQ(hpx::async(launch_process_get_message_action(), t).get(),
        std::string("accessed"));
}

// nothing connects: this has to be reported
void test_failures(
    process::remote_launcher const& launcher, std::string const& exe)
{
    HPX_TEST_THROW(process::launch_connecting_locality(
                       process::on_host("localhost",
                           process::launcher_command(
                               {"/bin/sh", "-c", "exit 5", "{host}"})),
                       exe),
        hpx::exception);
    HPX_TEST_THROW(
        process::launch_connecting_locality(
            process::on_host("localhost", launcher), exe + "-does-not-exist"),
        hpx::exception);

    // another machine (an address reserved for documentation) can't reach
    // this locality at 127.0.0.1
    HPX_TEST_THROW(process::launch_connecting_locality(
                       process::on_host("192.0.2.1", launcher), exe),
        hpx::exception);

    HPX_TEST_EQ(hpx::find_all_localities().size(), std::size_t(1));
}

bool is_usable(process::remote_launcher const& launcher)
{
    try
    {
        process::child c = process::execute(hpx::find_here(),
            process::on_host("localhost", launcher),
            process::run_exe("/bin/sh"),
            process::set_args(std::vector<std::string>{"sh", "-c", "exit 3"}),
            process::throw_on_error());
        return c.wait_for_exit(hpx::launch::sync) == 3;
    }
    catch (hpx::exception const&)
    {
        return false;    // it isn't installed
    }
}

int hpx_main(hpx::program_options::variables_map& vm)
{
    std::string const exe = vm["launch"].as<std::string>();

    // the shell gets the host as $0 and the command as $1
    process::remote_launcher const shell = process::launcher_command(
        {"/bin/sh", "-c", R"(exec /bin/sh -c "$1")", "{host}"});
    test_launch(shell, exe, "test_server_shell");
    test_launch(shell,
        hpx::filesystem::to_string(hpx::filesystem::relative(exe)),
        "test_server_relative");
    test_late_locality(exe);
    test_failures(shell, exe);

    process::remote_launcher const ssh = process::ssh("-oConnectTimeout=10");
    if (is_usable(ssh))
    {
        std::cout << "launching with ssh" << std::endl;
        test_launch(ssh, exe, "test_server_ssh");
    }
    else
    {
        std::cout << "no ssh to localhost, this part is skipped" << std::endl;
    }

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("launch,l", value<std::string>()->required(),
        "the process that will be launched and which connects back");

    // This explicitly enables the component we depend on (it is disabled by
    // default to avoid being loaded outside of this test).
    std::vector<std::string> const cfg = {"hpx.expect_connecting_localities!=1",
        "hpx.components.launch_process_test_server.enabled!=1"};

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = cfg;

    HPX_TEST_EQ_MSG(hpx::init(argc, argv, init_args), 0,
        "HPX main exited with non-zero status");

    return hpx::util::report_errors();
}
#endif
