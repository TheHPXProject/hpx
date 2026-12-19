//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::components::process::child::locality(): a locality launched by
// launch_connecting_locality sends its id to the launcher once it has started,
// which the launcher's child returns. It is the id the new locality has (as an
// action that runs there tells), also if two localities are launched at the
// same time. A child process that isn't a locality has none.
//
// A launch under a name that is held already fails before it starts a process.
// A launch that fails releases its name: one whose program can't be run, and
// one whose initializer throws once the process was started (the process is
// ended then, it doesn't connect).
//
// Launched with hpx::launch::async, the child is returned before the new
// locality has connected, and its locality() becomes ready once it has. It
// fails if the program ends before it connects: by itself, or because the
// caller gave up waiting and ended it, but not if it ends right after it has
// connected.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/filesystem.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include "launched_locality.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <string>
#include <vector>

namespace process = hpx::components::process;

namespace {

    // an initializer that fails the launch once the process was started
    struct fail_once_started
#if defined(HPX_WINDOWS)
      : hpx::process::windows::initializers::initializer_base
#else
      : hpx::process::posix::initializers::initializer_base
#endif
    {
#if defined(HPX_WINDOWS)
        template <typename WindowsExecutor>
        void on_CreateProcess_success(WindowsExecutor&) const
#else
        template <typename PosixExecutor>
        void on_fork_success(PosixExecutor&) const
#endif
        {
            throw std::runtime_error("fail_once_started");
        }

        // (sent to where the process is started)
        template <typename Archive>
        void serialize(Archive&, unsigned)
        {
        }
    };

    // the worker that is launched (worker_launched_locality)
    std::string exe;

    // the name the launched locality reports its startup to, for the given
    // spawn id (see launch_connecting_locality)
    std::string startup_name(std::uint64_t spawn_id)
    {
        return hpx::filesystem::to_string(hpx::filesystem::path(exe).stem()) +
            "/" + std::to_string(spawn_id);
    }

    // a locality that disconnects isn't gone here at once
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

    // checks the id the child of a launched locality returns, and that the
    // name it was started under is gone
    hpx::id_type check_launched(process::child const& c, std::uint64_t spawn_id)
    {
        hpx::id_type const id = c.locality(hpx::launch::sync);
        HPX_TEST(id);
        HPX_TEST_NEQ(id, hpx::find_here());

        // both overloads return the same
        HPX_TEST_EQ(c.locality().get(), id);

        // the launched locality knows itself by this id
        HPX_TEST_EQ(hpx::async(launched_locality_here_action(), id).get(), id);

        // and AGAS knows it
        std::vector<hpx::id_type> const localities = hpx::find_all_localities();
        HPX_TEST(std::ranges::find(localities, id) != localities.end());

        // the name of its startup was unregistered
        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST(!hpx::agas::resolve_name(
            hpx::launch::sync, startup_name(spawn_id), ec));

        return id;
    }

    void test_launch()
    {
        std::size_t const before = hpx::find_all_localities().size();

        // the worker waits for this latch before it disconnects
        hpx::distributed::latch done(2);
        done.register_as(launched_locality::done_latch);

        process::child c = process::launch_connecting_locality(exe, {}, {}, 1);
        hpx::id_type const id = check_launched(c, 1);

        done.arrive_and_wait();
        HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST(wait_for_localities(before));

        // the id stays known after the locality is gone
        HPX_TEST_EQ(c.locality(hpx::launch::sync), id);
    }

    // two localities launched at the same time get their own ids
    void test_parallel_launches()
    {
        std::size_t const before = hpx::find_all_localities().size();

        hpx::distributed::latch done(3);
        done.register_as(launched_locality::done_latch);

        hpx::future<process::child> f1 = hpx::async(
            [] { return process::launch_connecting_locality(exe, {}, {}, 2); });
        hpx::future<process::child> f2 = hpx::async(
            [] { return process::launch_connecting_locality(exe, {}, {}, 3); });

        process::child c1 = f1.get();
        process::child c2 = f2.get();
        hpx::id_type const id1 = check_launched(c1, 2);
        hpx::id_type const id2 = check_launched(c2, 3);
        HPX_TEST_NEQ(id1, id2);
        HPX_TEST_EQ(hpx::find_all_localities().size(), before + 2);

        done.arrive_and_wait();
        HPX_TEST_EQ(c1.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST_EQ(c2.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST(wait_for_localities(before));
    }

    // A launch under a name that another launch holds fails without starting
    // a process (whose locality could send its id to the other launch), and
    // leaves the name to its holder.
    void test_name_taken()
    {
        std::size_t const before = hpx::find_all_localities().size();

        // (anything registered under the name holds it)
        std::string const name = startup_name(7);
        HPX_TEST(hpx::agas::register_name(
            hpx::launch::sync, name, hpx::find_here()));

        bool caught = false;
        try
        {
            process::launch_connecting_locality(exe, {}, {}, 7);
        }
        catch (hpx::exception const& e)
        {
            caught = e.get_error() == hpx::error::bad_parameter;
        }
        HPX_TEST(caught);

        // A worker that was started would have connected by now (the other
        // launches of this test take well below a second).
        hpx::this_thread::sleep_for(std::chrono::seconds(3));
        HPX_TEST_EQ(hpx::find_all_localities().size(), before);

        HPX_TEST_EQ(
            hpx::agas::resolve_name(hpx::launch::sync, name), hpx::find_here());
        hpx::agas::unregister_name(hpx::launch::sync, name);
    }

    // A program that can't be run: the launch fails, and releases the name
    // (another launch under it fails the same way, not because the name is
    // taken).
    void test_failed_start_releases_name()
    {
        std::string const missing = "/nonexistent/hpx_missing_worker";
        std::string const name = "hpx_missing_worker/8";

        for (int i = 0; i != 2; ++i)
        {
            bool caught = false;
            try
            {
                process::launch_connecting_locality(missing, {}, {}, 8);
            }
            catch (hpx::exception const& e)
            {
                caught = e.get_error() == hpx::error::kernel_error;
            }
            HPX_TEST(caught);

            hpx::error_code ec(hpx::throwmode::lightweight);
            HPX_TEST(!hpx::agas::resolve_name(hpx::launch::sync, name, ec));
        }
    }

    // A caller holds the wait_on_latch it passed to hpx::process::execute
    // (which takes it by reference) past a launch that failed: the launch
    // released the name all the same (see wait_on_latch::on_launch_error),
    // so a launch with another initializer can use it right away, and the
    // held initializer reports no locality.
    void test_failed_launch_releases_held_name()
    {
        std::string const missing = "/nonexistent/hpx_missing_worker";
        std::string const name = "hpx_held_latch/11";

        // launches the missing program with the given initializer, returns
        // whether the launch failed because the program couldn't be run (not
        // with bad_parameter: the name wasn't taken)
        auto const launch = [&](process::wait_on_latch const& latch) {
            // (throw_on_error comes first: it tells that the program couldn't
            // be run before wait_on_latch would wait for it)
            try
            {
                hpx::process::execute(hpx::process::run_exe(missing),
                    hpx::process::set_args(
                        std::vector<std::string>{"hpx_missing_worker"}),
                    hpx::process::throw_on_error(), latch);
            }
            catch (hpx::exception const& e)
            {
                return e.get_error() == hpx::error::kernel_error;
            }
            return false;
        };

        // the caller holds this initializer, execute gets a reference to it
        process::wait_on_latch held(name);
        HPX_TEST(launch(held));

        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST(!hpx::agas::resolve_name(hpx::launch::sync, name, ec));

        // another initializer under the same name
        HPX_TEST(launch(process::wait_on_latch(name)));
        HPX_TEST(!hpx::agas::resolve_name(hpx::launch::sync, name, ec));

        HPX_TEST(!held.locality());
    }

    // An initializer throws once the process was started, before the one that
    // waits for the locality to connect: the process is ended, so it doesn't
    // connect, and the name is released.
    void test_failed_initializer_releases_name()
    {
        std::size_t const before = hpx::find_all_localities().size();

        bool caught = false;
        try
        {
            process::launch_connecting_locality(
                exe, {}, {}, 9, fail_once_started());
        }
        catch (std::exception const&)
        {
            caught = true;
        }
        HPX_TEST(caught);

        hpx::error_code ec(hpx::throwmode::lightweight);
        HPX_TEST(
            !hpx::agas::resolve_name(hpx::launch::sync, startup_name(9), ec));

        // A worker that still ran would have connected by now (see
        // test_name_taken).
        hpx::this_thread::sleep_for(std::chrono::seconds(3));
        HPX_TEST_EQ(hpx::find_all_localities().size(), before);
    }

    // Launched without waiting: the child is returned at once, and its
    // locality() becomes ready with the id of the new locality once it has
    // connected.
    void test_async_launch()
    {
        std::size_t const before = hpx::find_all_localities().size();

        hpx::distributed::latch done(2);
        done.register_as(launched_locality::done_latch);

        process::child c = process::launch_connecting_locality(
            hpx::launch::async, exe, {}, {}, 4);

        hpx::future<hpx::id_type> id = c.locality();
        HPX_TEST(
            id.wait_for(std::chrono::seconds(60)) == hpx::future_status::ready);
        HPX_TEST_EQ(check_launched(c, 4), id.get());

        done.arrive_and_wait();
        HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST(wait_for_localities(before));
    }

    // checks that the locality() of a child that ended before it connected
    // fails with network_error, and that its startup name was released
    void check_never_connected(process::child const& c, std::uint64_t spawn_id)
    {
        hpx::error_code ec(hpx::throwmode::lightweight);
        c.locality().get(ec);
        HPX_TEST(ec.value() == static_cast<int>(hpx::error::network_error));

        // (the name is released right before the future fails)
        hpx::error_code ec2(hpx::throwmode::lightweight);
        HPX_TEST(!hpx::agas::resolve_name(
            hpx::launch::sync, startup_name(spawn_id), ec2));
    }

    // A launched locality that disconnects and exits as soon as it has
    // connected: its id has arrived, so locality() has it, also if the exit
    // is seen before the name is unregistered.
    void test_async_exit_after_connecting()
    {
        std::size_t const before = hpx::find_all_localities().size();

        process::child c = process::launch_connecting_locality(
            hpx::launch::async, exe, {"--exit-after-connecting"}, {}, 10);

        hpx::error_code ec(hpx::throwmode::lightweight);
        hpx::id_type const id = c.locality().get(ec);
        HPX_TEST(!ec);
        HPX_TEST(id);
        HPX_TEST_NEQ(id, hpx::find_here());

        HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 0);
        HPX_TEST(wait_for_localities(before));

        // the name of its startup was unregistered
        hpx::error_code ec2(hpx::throwmode::lightweight);
        HPX_TEST(
            !hpx::agas::resolve_name(hpx::launch::sync, startup_name(10), ec2));
    }

    // a launched program that exits before it connects
    void test_async_exit_before_connecting()
    {
        process::child c = process::launch_connecting_locality(
            hpx::launch::async, exe, {"--exit-before-connecting"}, {}, 5);

        check_never_connected(c, 5);
        HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 3);
    }

    // A launched program that doesn't connect within the time the caller is
    // willing to wait: the caller still has the child, and ends it.
    void test_async_give_up_waiting()
    {
        process::child c = process::launch_connecting_locality(
            hpx::launch::async, exe, {"--never-connect"}, {}, 6);

        hpx::future<hpx::id_type> id = c.locality();
        HPX_TEST(id.wait_for(std::chrono::seconds(2)) ==
            hpx::future_status::timeout);

        c.terminate(hpx::launch::sync);
        check_never_connected(c, 6);
    }

    // a child process that isn't a locality has no locality's id
    void test_not_a_locality()
    {
        std::string const shell =
            hpx::filesystem::to_string(hpx::process::shell_path());
#if defined(HPX_WINDOWS)
        std::vector<std::string> const args = {shell, "/c", "exit 7"};
#else
        std::vector<std::string> const args = {shell, "-c", "exit 7"};
#endif
        process::child c =
            process::execute(hpx::find_here(), process::run_exe(shell),
                process::set_args(args), process::throw_on_error());

        HPX_TEST_EQ(c.locality(hpx::launch::sync), hpx::invalid_id);
        HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 7);
        HPX_TEST_EQ(c.locality(hpx::launch::sync), hpx::invalid_id);
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    if (vm.count("launch") != 0)
    {
        exe = vm["launch"].as<std::string>();
    }
    else
    {
        // where the HPX executables are
        hpx::filesystem::path const path =
            hpx::filesystem::path(hpx::util::find_prefix()) / "bin" /
            "worker_launched_locality" HPX_EXECUTABLE_EXTENSION;
        exe = hpx::filesystem::to_string(path);
    }

    test_launch();
    test_parallel_launches();
    test_name_taken();
    test_failed_start_releases_name();
    test_failed_launch_releases_held_name();
    test_failed_initializer_releases_name();
    test_async_launch();
    test_async_exit_after_connecting();
    test_async_exit_before_connecting();
    test_async_give_up_waiting();
    test_not_a_locality();

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    using namespace hpx::program_options;
    options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");

    desc_commandline.add_options()("launch", value<std::string>(),
        "the worker executable that is launched and connects back");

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
