//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::process::wait_for_exit_for: a child that runs longer than the wait
// gives no exit code, one that exits in time gives its exit code, and one that
// still runs can be ended and then waited for. The child is this program,
// started with --sleep-ms=<ms>: it sleeps that long and exits with 7.

#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

    constexpr char const* sleep_option = "--sleep-ms=";
    constexpr int child_exit_code = 7;

    hpx::process::child start_sleeping(std::string const& exe, int ms)
    {
        std::vector<std::string> const args = {
            exe, sleep_option + std::to_string(ms)};
        return hpx::process::execute(hpx::process::run_exe(exe),
            hpx::process::set_args(args), hpx::process::throw_on_error());
    }
}    // namespace

int main(int argc, char* argv[])
{
    // the child
    if (argc > 1 &&
        std::strncmp(argv[1], sleep_option, std::strlen(sleep_option)) == 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(
            std::atoi(argv[1] + std::strlen(sleep_option))));
        return child_exit_code;
    }

    std::string const exe = hpx::util::get_executable_filename(argv[0]);

    {
        // still running after a short wait, exited after a long one
        auto const child = start_sleeping(exe, 1000);

        std::optional<int> const early = hpx::process::wait_for_exit_for(
            child, std::chrono::milliseconds(50));
        HPX_TEST(!early.has_value());

        std::optional<int> const late =
            hpx::process::wait_for_exit_for(child, std::chrono::seconds(60));
        HPX_TEST(late.has_value());
        if (late)
        {
            HPX_TEST_EQ(*late, child_exit_code);
        }
    }

    {
        // a child that still runs can be ended, and then waited for
        auto const child = start_sleeping(exe, 60000);

        HPX_TEST(!hpx::process::wait_for_exit_for(
            child, std::chrono::milliseconds(50))
                .has_value());

        hpx::process::terminate(child);

        hpx::error_code ec;
        std::optional<int> const ended = hpx::process::wait_for_exit_for(
            child, std::chrono::seconds(60), ec);
        HPX_TEST(!ec);
        HPX_TEST(ended.has_value());
        if (ended)
        {
            HPX_TEST_NEQ(*ended, child_exit_code);
        }
    }

    return hpx::util::report_errors();
}
