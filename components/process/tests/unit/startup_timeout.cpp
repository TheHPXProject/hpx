//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx.startup_timeout: a locality that connects to a running application, and
// that hasn't started within this time, ends its process with an exit code of
// its own. Without it, such a locality could wait forever if locality 0 was
// lost meanwhile. This test launches localities that
//
// - never get an answer to their registration,
// - register, and then hang in a startup function. The application knows them
//   then, and wouldn't end until they are removed with hpx::force_disconnect.
// - start in time, and run for longer than the limit: they aren't ended.

#include <hpx/config.hpp>

#if !defined(HPX_COMPUTE_DEVICE_CODE)
#include <hpx/hpx.hpp>
#include <hpx/hpx_init.hpp>
#include <hpx/include/process.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/testing.hpp>

#include <asio/io_context.hpp>
#include <asio/ip/address.hpp>
#include <asio/ip/tcp.hpp>

#include <cstddef>
#include <string>
#include <vector>

namespace process = hpx::components::process;

namespace {

    // the worker that is launched (worker_startup_timeout)
    std::string exe;

    // Launches the worker with a limit (in seconds) that it exceeds
    void check_ended(std::vector<std::string> args, int const limit)
    {
        args.emplace_back(
            "--hpx:ini=hpx.startup_timeout=" + std::to_string(limit));

        process::child c = process::launch_connecting_locality(
            hpx::launch::async, exe, args, {});

        // the launch fails, as the process has ended before it has connected
        hpx::error_code ec(hpx::throwmode::lightweight);
        c.locality().get(ec);
        HPX_TEST_EQ(ec.value(), static_cast<int>(hpx::error::network_error));

        HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync),
            hpx::detail::startup_timeout_exit_code);
    }

    // The limit isn't a number: the locality doesn't start at all, but says so
    void test_invalid_limit()
    {
        process::child c = process::launch_connecting_locality(
            hpx::launch::async, exe, {"--hpx:ini=hpx.startup_timeout=30s"}, {});

        hpx::error_code ec(hpx::throwmode::lightweight);
        c.locality().get(ec);
        HPX_TEST_EQ(ec.value(), static_cast<int>(hpx::error::network_error));

        int const exit_code = c.wait_for_exit(hpx::launch::sync);
        // what hpx::init returns after it has reported the error, not that of a
        // crash (POSIX keeps only the lowest 8 bits)
        HPX_TEST(exit_code == -1 || exit_code == 255);
    }

    // Something accepts the connections at the address of AGAS, but nobody
    // reads what is sent there
    void test_unanswered_registration()
    {
        asio::io_context io;
        asio::ip::tcp::acceptor const silent(io,
            asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0));

        check_ended({"--hpx:agas=127.0.0.1:" +
                        std::to_string(silent.local_endpoint().port())},
            5);
    }

    // hpx::force_disconnect fails if HPX doesn't support it
#if defined(HPX_HAVE_FORCE_DISCONNECT)
    // Removes the localities the application still knows, but for this one. The
    // limit is long enough to register on a slow machine.
    void test_hanging_startup()
    {
        check_ended({"--hang-at-startup"}, 20);

        std::vector<hpx::id_type> const remote = hpx::find_remote_localities();
        HPX_TEST_EQ(remote.size(), static_cast<std::size_t>(1));
        for (hpx::id_type const& locality : remote)
        {
            HPX_TEST_EQ(hpx::force_disconnect(locality), 0);
        }
        HPX_TEST(hpx::find_remote_localities().empty());
    }
#endif

    // The limit is long enough for a slow machine, the locality runs for
    // longer
    void test_running_locality()
    {
        process::child c = process::launch_connecting_locality(
            exe, {"--run-for=22000", "--hpx:ini=hpx.startup_timeout=20"}, {});
        HPX_TEST(c.locality(hpx::launch::sync));
        HPX_TEST_EQ(c.wait_for_exit(hpx::launch::sync), 0);
    }
}    // namespace

int hpx_main(hpx::program_options::variables_map& vm)
{
    exe = vm["launch"].as<std::string>();

    test_invalid_limit();

    // The first two at the same time, as they mostly wait. The last one has to
    // know that the locality that is still there is its own.
    hpx::future<void> running = hpx::async(&test_running_locality);
    hpx::future<void> unanswered = hpx::async(&test_unanswered_registration);
    hpx::wait_all(running, unanswered);
    running.get();
    unanswered.get();

#if defined(HPX_HAVE_FORCE_DISCONNECT)
    test_hanging_startup();
#endif

    return hpx::finalize();
}

int main(int argc, char* argv[])
{
    hpx::program_options::options_description desc_commandline(
        "Usage: " HPX_APPLICATION_STRING " [options]");
    desc_commandline.add_options()("launch,l",
        hpx::program_options::value<std::string>()->required(),
        "the process that will be launched and which connects back");

    hpx::init_params init_args;
    init_args.desc_cmdline = desc_commandline;
    init_args.cfg = {"hpx.expect_connecting_localities=1"};

    HPX_TEST_EQ(hpx::init(argc, argv, init_args), 0);
    return hpx::util::report_errors();
}

#endif
