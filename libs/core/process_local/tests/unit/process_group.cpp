//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::process::process_group, hpx::process::time_limit,
// hpx::process::wait_until_exited, hpx::process::run_exe_from_path and
// hpx::process::search_path. The children are this program: with --spawn it
// starts itself with --sleep (a grandchild) and sleeps; with --sleep it
// writes one marker file at once and another after 4 seconds, unless it was
// stopped, and sleeps; with --exit it exits with 3.

#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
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

    // written by the grandchild when it starts, and 4 seconds later (in the
    // working directory)
    char const* const started_marker = "hpx_process_group.started";
    char const* const late_marker = "hpx_process_group.late";

    void remove_markers()
    {
        std::remove(started_marker);
        std::remove(late_marker);
    }

    bool exists(char const* name)
    {
        return std::ifstream(name).good();
    }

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

    // whether the grandchild has started, within 10 seconds
    bool grandchild_started()
    {
        auto const start = clock::now();
        while (!exists(started_marker))
        {
            if (seconds_since(start) > 10.0)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return true;
    }

    // whether the grandchild ran and was stopped: it wrote the first marker
    // but not the late one by the time it would have (this doesn't ask
    // whether the group runs, as on POSIX systems a killed grandchild may
    // stay a zombie where nothing collects it, as in a container whose
    // first process doesn't)
    bool grandchild_stopped(clock::time_point start)
    {
        std::this_thread::sleep_for(
            std::chrono::seconds(6) - (clock::now() - start));
        bool const stopped = exists(started_marker) && !exists(late_marker);
        remove_markers();
        return stopped;
    }

    // A child that started a grandchild and runs longer than its limit is
    // stopped together with the grandchild.
    void test_time_limit_stops_the_group(std::string const& exe)
    {
        remove_markers();
        hpx::process::process_group group;
        auto const start_time = clock::now();
        hpx::process::child const child = start(exe, "--spawn", group);
        bool expired = false;
        {
            hpx::process::time_limit limit(
                group, std::chrono::seconds(2), std::chrono::seconds(5));
            HPX_TEST(hpx::process::wait_until_exited(child));
            expired = limit.finish();
            HPX_TEST(limit.expired());
        }
        double const took = seconds_since(start_time);
        hpx::process::wait_for_exit(child);
        std::cout << "a group was stopped after " << took << " s\n";

        HPX_TEST(expired);
        HPX_TEST_LT(took, 5.0);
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
        remove_markers();
        hpx::process::process_group group;
        auto const start_time = clock::now();
        hpx::process::child const child = start(exe, "--spawn", group);
        HPX_TEST(grandchild_started());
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

    // run_exe_from_path goes on to the next entry of the PATH after one that
    // can't be run, as execvp does: the first has a script whose interpreter
    // doesn't exist (execve fails with ENOENT), the second one that runs.
    void test_run_exe_from_path_goes_on()
    {
        std::string const name = "hpx_process_group_probe";
        std::string const broken = "hpx_process_group_broken";
        std::string const working = "hpx_process_group_working";
        std::filesystem::create_directory(broken);
        std::filesystem::create_directory(working);
        {
            std::ofstream probe(broken + "/" + name);
            probe << "#!/hpx_no_such_dir/sh\nexit 1\n";
        }
        {
            std::ofstream probe(working + "/" + name);
            probe << "#!/bin/sh\nexit 7\n";
        }
        ::chmod((broken + "/" + name).c_str(), 0755);
        ::chmod((working + "/" + name).c_str(), 0755);

        char const* const old_path = ::getenv("PATH");
        std::string const saved = old_path != nullptr ? old_path : "";
        ::setenv("PATH", (broken + ":" + working).c_str(), 1);

        int code = -1;
        try
        {
            std::vector<std::string> const args = {name};
            hpx::process::child const child = hpx::process::execute(
                hpx::process::run_exe_from_path(name),
                hpx::process::set_args(args), hpx::process::throw_on_error());
            code = hpx::process::wait_for_exit(child);
        }
        catch (std::exception const& e)
        {
            std::cout << "run_exe_from_path failed: " << e.what() << "\n";
        }

        if (old_path != nullptr)
            ::setenv("PATH", saved.c_str(), 1);
        else
            ::unsetenv("PATH");
        std::filesystem::remove_all(broken);
        std::filesystem::remove_all(working);

        HPX_TEST_EQ(code, 7);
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
        std::ofstream(started_marker) << "x\n";
        std::this_thread::sleep_for(std::chrono::seconds(4));
        std::ofstream(late_marker) << "x\n";
        std::this_thread::sleep_for(std::chrono::seconds(56));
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
    test_run_exe_from_path_goes_on();
#endif

    return hpx::util::report_errors();
}
