//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The time limit of hpx_tune's children (run_command, run_program): a command
// that runs longer than its limit is stopped together with what it started (a
// process it left running in the background keeps the output pipe open, so the
// parent would wait for it too if only the command were stopped; it would also
// write a file if it ran on), its lines up to then are kept, its output is
// collected up to its end, and it reports exit code 124; a command that ends in
// time keeps its own exit code. A command whose lines can't be taken (on_line
// throws) is stopped too, also without a limit (then the command alone, not
// what it started) and when it ignores SIGTERM. On
// POSIX systems (where setsid exists), a process that left the command's
// process group and goes on writing doesn't keep the output's collection from
// ending after the stop. A child that closes its output and goes on running is
// stopped at its limit as well. The test doesn't start the runtime.

#include <hpx/modules/format.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/testing.hpp>

#include "../child.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

    // the test started as a child of itself: it closes its standard output
    // and goes on running for 30 seconds
    constexpr char const* linger_option = "--close-output-and-linger";

    // written by the background process of long_command 4 seconds after its
    // start, unless it was stopped (in the test's working directory)
    char const* const marker = "hpx_tune_child_timeout.marker";

    // writes a prefixed line, starts a process in the background and waits
    // in the foreground for about a minute (cmd.exe: ping, as it has no
    // sleep). The background process holds the output pipe: it writes a
    // prefixed line when it runs, the marker after 4 seconds, and then waits
    // for about a minute.
#if defined(_WIN32)
    std::string const long_command =
        "echo hpx_tune_timeout:started& "
        R"(start /b cmd /c "echo hpx_tune_timeout:ready& )"
        "ping -n 5 127.0.0.1 > nul & echo x> hpx_tune_child_timeout.marker & "
        R"(ping -n 57 127.0.0.1 > nul"& )"
        "ping -n 61 127.0.0.1";
    std::string const short_command = "echo hpx_tune_timeout:done& exit 3";
#else
    std::string const long_command =
        "echo hpx_tune_timeout:started; "
        "(echo hpx_tune_timeout:ready; sleep 4; "
        "echo x > hpx_tune_child_timeout.marker; sleep 56) & "
        "sleep 60";
    std::string const short_command = "echo hpx_tune_timeout:done; exit 3";
#endif

    // writes a prefixed line and then waits for 15 seconds, ignoring
    // SIGTERM (on POSIX systems). Without a time limit only the command
    // itself is stopped, so the shell execs the wait (POSIX), or the wait
    // gets none of the test's standard handles (cmd.exe can't exec): what
    // is left doesn't keep CTest waiting.
#if defined(_WIN32)
    std::string const stubborn_command =
        "echo hpx_tune_timeout:line& ping -n 16 127.0.0.1 < nul > nul 2>&1";
#else
    std::string const stubborn_command =
        "trap '' TERM; echo hpx_tune_timeout:line; exec sleep 15";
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

int main(int argc, char* argv[])
{
    using clock = std::chrono::steady_clock;

    if (argc > 1 && std::strcmp(argv[1], linger_option) == 0)
    {
#if defined(_WIN32)
        _close(1);
#else
        close(1);
#endif
        std::this_thread::sleep_for(std::chrono::seconds(30));
        return 0;
    }

    {
        // a child that closes its output and goes on running is stopped at
        // its limit too: the end of its output doesn't end the supervision
        auto const start = clock::now();
        hpx_tune::child_output const out = hpx_tune::run_program(
            {hpx::util::get_executable_filename(), linger_option}, "timeout",
            {}, std::chrono::seconds(2));
        double const took = seconds_since(start);
        hpx::util::format_to(std::cout,
            "a child without output was stopped after {:g} s\n", took);
        HPX_TEST(out.timed_out);
        HPX_TEST_EQ(out.exit_code, 124);
        HPX_TEST_LT(took, 15.0);
    }

    {
        std::filesystem::remove(marker);
        auto const start = clock::now();
        hpx_tune::child_output const out = hpx_tune::run_command(
            long_command, "timeout", {}, std::chrono::seconds(2));
        double const took =
            std::chrono::duration<double>(clock::now() - start).count();
        hpx::util::format_to(std::cout, "stopped after {:g} s\n", took);

        HPX_TEST(out.timed_out);
        HPX_TEST_EQ(out.exit_code, 124);
        // the lines of the command and of its background process (which
        // ran when the command was stopped), in either order
        std::vector<std::string> lines = out.lines;
        std::sort(lines.begin(), lines.end());
        HPX_TEST(lines == (std::vector<std::string>{"ready", "started"}));

        // the background process was stopped: its output pipe reached its
        // end, which it holds until it exits, and that ended the collection
        // before the grace period of 10 seconds
        HPX_TEST(out.output_complete);
        HPX_TEST_LT(took, 10.0);

        // nor did it go on: the marker isn't written after the time it
        // would have been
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
        hpx::util::format_to(std::cout,
            "a failed on_line ended the command after {:g} s\n", took);
        HPX_TEST(thrown);
        HPX_TEST_LT(took, 10.0);
    }

#if !defined(_WIN32)
    if (std::system("command -v setsid > /dev/null 2>&1") == 0)
    {
        // a process in a session of its own goes on writing into the
        // output; the collection ends after the stop and the grace period.
        // The writer ends once a write fails (its output was closed, also
        // where SIGPIPE is ignored) and after 1200 lines (about a minute,
        // longer than the deadline below) in any case, and doesn't hold
        // this process's standard input and error.
        auto const start = clock::now();
        hpx_tune::child_output const out = hpx_tune::run_command(
            "setsid sh -c 'i=0; while [ $i -lt 1200 ] && "
            "echo hpx_tune_timeout:more; do i=$((i + 1)); sleep 0.05; "
            "done' < /dev/null 2> /dev/null & sleep 60",
            "timeout", {}, std::chrono::seconds(2));
        double const took = seconds_since(start);
        hpx::util::format_to(std::cout,
            "the output of an escaped writer was taken after {:g} s\n", took);
        HPX_TEST(out.timed_out);
        // the collection was cut off
        HPX_TEST(!out.output_complete);
        // the escaped writer did write
        HPX_TEST(!out.lines.empty() && out.lines.front() == "more");
        HPX_TEST_LT(took, 40.0);
    }
#endif

    return hpx::util::report_errors();
}
