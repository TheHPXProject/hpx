//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::process::process_group, hpx::process::time_limit,
// hpx::process::wait_until_exited, hpx::process::run_exe_from_path and
// hpx::process::search_path. The children are this program: with --spawn it
// starts itself with --sleep (a grandchild) and sleeps; with --sleep it
// writes a marker file after 3 seconds, unless it was stopped, and sleeps;
// with --exit it exits with 3.

#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#if !defined(HPX_WINDOWS)
#include <sys/stat.h>
#endif

namespace {

    using clock = std::chrono::steady_clock;

    // written by the grandchild 3 seconds after its start (in the working
    // directory)
    char const* const marker = "hpx_process_group.marker";

    double seconds_since(clock::time_point start)
    {
        return std::chrono::duration<double>(clock::now() - start).count();
    }

    hpx::process::child start(std::string const& exe, char const* mode,
        hpx::process::process_group& group)
    {
        std::vector<std::string> const args = {exe, mode};
        return hpx::process::execute(hpx::process::run_exe(exe),
            hpx::process::set_args(args), hpx::process::inherit_env(),
            hpx::process::start_in_group(group),
            hpx::process::throw_on_error());
    }

    // whether the grandchild was stopped: it didn't write the marker by the
    // time it would have (this doesn't ask whether the group runs, as on
    // POSIX systems a killed grandchild may stay a zombie where nothing
    // collects it, as in a container whose first process doesn't)
    bool grandchild_stopped(clock::time_point start)
    {
        std::this_thread::sleep_for(
            std::chrono::seconds(5) - (clock::now() - start));
        bool const stopped = !std::ifstream(marker).good();
        std::remove(marker);
        return stopped;
    }

    // A child that started a grandchild and runs longer than its limit is
    // stopped together with the grandchild.
    void test_time_limit_stops_the_group(std::string const& exe)
    {
        std::remove(marker);
        hpx::process::process_group group;
        auto const start_time = clock::now();
        hpx::process::child const child = start(exe, "--spawn", group);
        bool expired = false;
        {
            hpx::process::time_limit limit(
                group, std::chrono::seconds(1), std::chrono::seconds(5));
            HPX_TEST(hpx::process::wait_until_exited(child));
            expired = limit.finish();
            HPX_TEST(limit.expired());
        }
        double const took = seconds_since(start_time);
        hpx::process::wait_for_exit(child);
        std::cout << "a group was stopped after " << took << " s\n";

        HPX_TEST(expired);
        HPX_TEST_LT(took, 4.0);
        HPX_TEST(grandchild_stopped(start_time));
    }

    // A child that ends in time keeps its exit code, and nothing is
    // stopped.
    void test_time_limit_not_reached(std::string const& exe)
    {
        hpx::process::process_group group;
        hpx::process::child const child = start(exe, "--exit", group);
        hpx::process::time_limit limit(group, std::chrono::seconds(60));
        HPX_TEST(hpx::process::wait_until_exited(child));
        HPX_TEST(!limit.finish());
        HPX_TEST(!limit.grace_over());
        HPX_TEST_EQ(hpx::process::wait_for_exit(child), 3);
    }

    // Stopping a group without a time limit.
    void test_kill(std::string const& exe)
    {
        std::remove(marker);
        hpx::process::process_group group;
        auto const start_time = clock::now();
        hpx::process::child const child = start(exe, "--spawn", group);
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        HPX_TEST(group.running());
        group.kill();
        hpx::process::wait_for_exit(child);
        HPX_TEST(grandchild_stopped(start_time));
    }

    // run_exe_from_path: a program with a directory is that file, one that
    // isn't found isn't started.
    void test_run_exe_from_path(std::string const& exe)
    {
        std::vector<std::string> const args = {exe, "--exit"};
        hpx::process::child const child = hpx::process::execute(
            hpx::process::run_exe_from_path(exe), hpx::process::set_args(args),
            hpx::process::inherit_env(), hpx::process::throw_on_error());
        HPX_TEST_EQ(hpx::process::wait_for_exit(child), 3);

        std::string const missing = "hpx_process_group_no_such_program";
        bool thrown = false;
        try
        {
            std::vector<std::string> const missing_args = {missing};
            hpx::process::execute(hpx::process::run_exe_from_path(missing),
                hpx::process::set_args(missing_args),
                hpx::process::inherit_env(), hpx::process::throw_on_error());
        }
        catch (std::exception const&)
        {
            thrown = true;
        }
        HPX_TEST(thrown);
    }

#if !defined(HPX_WINDOWS)
    // search_path looks for a program as execvp does: a name with a slash is
    // used as it is, an empty entry of the search path is the working
    // directory, and the entries are tried in their order.
    void test_search_path()
    {
        HPX_TEST_EQ(hpx::process::search_path("a/b"), std::string("a/b"));
        HPX_TEST(!hpx::process::search_path("sh").empty());

        std::string const name = "hpx_process_group_probe";
        {
            std::ofstream probe(name);
            probe << "#!/bin/sh\n";
        }
        ::chmod(name.c_str(), 0755);

        HPX_TEST_EQ(
            hpx::process::search_path(name, ":/hpx_no_such_dir"), "./" + name);
        HPX_TEST_EQ(
            hpx::process::search_path(name, "/hpx_no_such_dir:"), "./" + name);
        HPX_TEST(hpx::process::search_path(name, "/hpx_no_such_dir").empty());

        std::remove(name.c_str());
    }
#endif
}    // namespace

int main(int argc, char* argv[])
{
    // the children
    if (argc > 1 && std::strcmp(argv[1], "--exit") == 0)
        return 3;
    if (argc > 1 && std::strcmp(argv[1], "--sleep") == 0)
    {
        std::this_thread::sleep_for(std::chrono::seconds(3));
        std::ofstream(marker) << "x\n";
        std::this_thread::sleep_for(std::chrono::seconds(57));
        return 0;
    }
    std::string const exe = hpx::util::get_executable_filename(argv[0]);
    if (argc > 1 && std::strcmp(argv[1], "--spawn") == 0)
    {
        // the grandchild runs on after this process (it isn't waited for)
        std::vector<std::string> const args = {exe, "--sleep"};
        hpx::process::execute(hpx::process::run_exe(exe),
            hpx::process::set_args(args), hpx::process::inherit_env(),
            hpx::process::throw_on_error());
        std::this_thread::sleep_for(std::chrono::seconds(60));
        return 0;
    }

    test_time_limit_stops_the_group(exe);
    test_time_limit_not_reached(exe);
    test_kill(exe);
    test_run_exe_from_path(exe);
#if !defined(HPX_WINDOWS)
    test_search_path();
#endif

    return hpx::util::report_errors();
}
