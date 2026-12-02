//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The time limit of hpx_tune's children (run_command, run_program): a command
// that runs longer than its limit is stopped together with what it started (a
// process it left running in the background keeps the output pipe open, so
// the parent would wait for it too if only the command were stopped; another
// would write a file if it ran on), its lines up to then are kept, and it reports exit code 124; a command that
// ends in time keeps its own exit code. A command whose lines can't be taken
// (on_line throws) is stopped too, also without a limit and when it ignores
// SIGTERM. On POSIX systems (where setsid exists), a process that left the
// command's process group and goes on writing doesn't keep the output's
// collection from ending after the stop. The test doesn't start the runtime.

#include <hpx/modules/testing.hpp>

#include "../child.hpp"

#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

    // written by a background process of long_command 4 seconds after its
    // start, unless it was stopped (in the test's working directory)
    char const* const marker = "hpx_tune_child_timeout.marker";

    // writes a prefixed line, starts a process in the background that waits
    // for about a minute and one that writes the marker after 4 seconds, and
    // waits in the foreground for about a minute (cmd.exe: ping, as it has no
    // sleep)
#if defined(_WIN32)
    std::string const long_command =
        "echo hpx_tune_timeout:started& "
        "start /b cmd /c \"ping -n 5 127.0.0.1 > nul & "
        "echo x> hpx_tune_child_timeout.marker\"& "
        "start /b ping -n 61 127.0.0.1& ping -n 61 127.0.0.1";
    std::string const short_command = "echo hpx_tune_timeout:done& exit 3";
#else
    std::string const long_command =
        "echo hpx_tune_timeout:started; "
        "(sleep 4; echo x > hpx_tune_child_timeout.marker) & "
        "sleep 60 & sleep 60";
    std::string const short_command = "echo hpx_tune_timeout:done; exit 3";
#endif

    // writes a prefixed line and then waits for 15 seconds, ignoring
    // SIGTERM (on POSIX systems)
#if defined(_WIN32)
    std::string const stubborn_command =
        "echo hpx_tune_timeout:line& ping -n 16 127.0.0.1";
#else
    std::string const stubborn_command =
        "trap '' TERM; echo hpx_tune_timeout:line; sleep 15";
#endif

    // thrown by on_line
    struct on_line_failed
    {
    };

    double seconds_since(std::chrono::steady_clock::time_point start)
    {
        return std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start)
            .count();
    }
}    // namespace

int main()
{
    using clock = std::chrono::steady_clock;

    {
        std::filesystem::remove(marker);
        auto const start = clock::now();
        hpx_tune::child_output const out = hpx_tune::run_command(
            long_command, "timeout", {}, std::chrono::seconds(2));
        double const took =
            std::chrono::duration<double>(clock::now() - start).count();
        std::cout << "stopped after " << took << " s\n";

        HPX_TEST(out.timed_out);
        HPX_TEST_EQ(out.exit_code, 124);
        HPX_TEST_EQ(out.lines.size(), std::size_t(1));
        if (!out.lines.empty())
        {
            HPX_TEST_EQ(out.lines.front(), std::string("started"));
        }
        // the background process was stopped too: it holds the output pipe
        // until it exits, and without the pipe's end the collection would
        // only end after the grace period of 10 seconds
        HPX_TEST_LT(took, 10.0);

        // and the background processes were stopped: the marker isn't
        // written after the time it would have been
        std::this_thread::sleep_for(std::chrono::seconds(6) -
            std::chrono::duration_cast<std::chrono::seconds>(
                clock::now() - start));
        HPX_TEST(!std::filesystem::exists(marker));
    }

    {
        hpx_tune::child_output const out = hpx_tune::run_command(
            short_command, "timeout", {}, std::chrono::seconds(60));
        HPX_TEST(!out.timed_out);
        HPX_TEST_EQ(out.exit_code, 3);
        HPX_TEST_EQ(out.lines.size(), std::size_t(1));
    }

    {
        // no limit
        hpx_tune::child_output const out =
            hpx_tune::run_command(short_command, "timeout");
        HPX_TEST(!out.timed_out);
        HPX_TEST_EQ(out.exit_code, 3);
    }

    {
        // on_line throws, without a limit: the command is stopped (killed,
        // as it ignores SIGTERM) and reaped before the exception goes on
        auto const start = clock::now();
        bool thrown = false;
        try
        {
            hpx_tune::run_command(stubborn_command, "timeout",
                [](std::string const&) { throw on_line_failed(); });
        }
        catch (on_line_failed const&)
        {
            thrown = true;
        }
        double const took = seconds_since(start);
        std::cout << "a failed on_line ended the command after " << took
                  << " s\n";
        HPX_TEST(thrown);
        HPX_TEST_LT(took, 10.0);
    }

#if !defined(_WIN32)
    if (std::system("command -v setsid > /dev/null 2>&1") == 0)
    {
        // a process in a session of its own goes on writing into the
        // output; the collection ends after the stop and the grace period
        auto const start = clock::now();
        hpx_tune::child_output const out = hpx_tune::run_command(
            "setsid sh -c 'while :; do echo hpx_tune_timeout:more; "
            "sleep 0.05; done' & sleep 60",
            "timeout", {}, std::chrono::seconds(2));
        double const took = seconds_since(start);
        std::cout << "the output of an escaped writer was taken after " << took
                  << " s\n";
        HPX_TEST(out.timed_out);
        // the escaped writer did write
        HPX_TEST(!out.lines.empty() && out.lines.front() == "more");
        HPX_TEST_LT(took, 40.0);
    }
#endif

    return hpx::util::report_errors();
}
