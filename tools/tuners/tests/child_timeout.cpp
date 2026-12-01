//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The time limit of hpx_tune's children (run_command, run_program): a command
// that runs longer than its limit is stopped together with what it started (a
// process it left running in the background keeps the output pipe open, so
// the parent would wait for it too if only the command were stopped), its
// lines up to then are kept, and it reports exit code 124; a command that
// ends in time keeps its own exit code. The test doesn't start the runtime.

#include <hpx/modules/testing.hpp>

#include "../child.hpp"

#include <chrono>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

namespace {

    // writes a prefixed line, starts a process in the background and waits
    // in the foreground, both for about a minute (cmd.exe: ping, as it has no
    // sleep)
#if defined(_WIN32)
    std::string const long_command =
        "echo hpx_tune_timeout:started& "
        "start /b ping -n 61 127.0.0.1& ping -n 61 127.0.0.1";
    std::string const short_command = "echo hpx_tune_timeout:done& exit 3";
#else
    std::string const long_command =
        "echo hpx_tune_timeout:started; sleep 60 & sleep 60";
    std::string const short_command = "echo hpx_tune_timeout:done; exit 3";
#endif
}    // namespace

int main()
{
    using clock = std::chrono::steady_clock;

    {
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
        // the background process was stopped too (the grace period before
        // SIGKILL is 10 seconds)
        HPX_TEST_LT(took, 30.0);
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

    return hpx::util::report_errors();
}
