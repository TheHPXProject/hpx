//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// hpx::process::wait_for_exit_for: a child that still runs gives no exit code,
// one that exits in time gives its exit code, and one that still runs can be
// ended and then waited for. The child is this program, started with
// --wait-for-input: it reads its standard input until its end (until this
// program closes the pipe to it) and exits with 7, so it runs exactly as long
// as this program wants.

#include <hpx/modules/iostream.hpp>
#include <hpx/modules/prefix.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#if defined(__linux__)
#include <cerrno>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <chrono>
#include <cstring>
#include <iostream>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace {

    using hpx::iostream::file_descriptor;
    using hpx::iostream::file_descriptor_sink;
    using hpx::iostream::file_descriptor_source;

    constexpr char const* wait_option = "--wait-for-input";
    constexpr int child_exit_code = 7;

    // a child that runs until the returned pipe's sink is closed
    struct waiting_child
    {
        std::optional<hpx::process::process_handle> child;
        std::optional<file_descriptor_sink> release;
    };

    waiting_child start_waiting(std::string const& exe)
    {
        std::vector<std::string> const args = {exe, wait_option};
        hpx::process::pipe in = hpx::process::create_pipe();

        waiting_child result;
        {
            file_descriptor_source const child_in(
                in.source, file_descriptor::flags::close_handle);
            result.child.emplace(hpx::process::execute(
                hpx::process::run_exe(exe), hpx::process::set_args(args),
                hpx::process::bind_stdin(child_in), hpx::process::inherit_env(),
                hpx::process::throw_on_error()));
        }
        result.release.emplace(in.sink, file_descriptor::flags::close_handle);
        return result;
    }
}    // namespace

int main(int argc, char* argv[])
{
    // the child
    if (argc > 1 && std::strcmp(argv[1], wait_option) == 0)
    {
        std::string line;
        while (std::getline(std::cin, line))
        {
        }
        return child_exit_code;
    }

    std::string const exe = hpx::util::get_executable_filename(argv[0]);

    {
        // still running after a short wait, exited after its release
        waiting_child c = start_waiting(exe);

        std::optional<int> const early = hpx::process::wait_for_exit_for(
            *c.child, std::chrono::milliseconds(50));
        HPX_TEST(!early.has_value());

        c.release.reset();    // the end of the child's input

        std::optional<int> const late =
            hpx::process::wait_for_exit_for(*c.child, std::chrono::seconds(60));
        HPX_TEST(late.has_value());
        if (late)
        {
            HPX_TEST_EQ(*late, child_exit_code);
        }
    }

#if defined(__linux__) && defined(SYS_pidfd_open) &&                           \
    defined(SYS_pidfd_send_signal)
    {
        // Model an external reaper, then substitute a known live numeric pid.
        // Signal zero probes the target without delivering a signal to it.
        int const self_fd =
            static_cast<int>(::syscall(SYS_pidfd_open, ::getpid(), 0U));
        if (self_fd >= 0)
        {
            ::close(self_fd);
            waiting_child c = start_waiting(exe);
            auto copy = *c.child;
            c.child.reset();
            HPX_TEST_EQ(copy.handle.use_count(), 1);
            HPX_TEST_EQ(copy.handle->signal(copy.pid, 0), 0);
            c.release.reset();
            int status;
            pid_t reaped;
            do
            {
                reaped = ::waitpid(copy.pid, &status, 0);
            } while (reaped < 0 && errno == EINTR);
            HPX_TEST_EQ(reaped, copy.pid);
            int const probe = copy.handle->signal(::getpid(), 0);
            int const error = errno;
            HPX_TEST_EQ(probe, -1);
            HPX_TEST_EQ(error, ESRCH);
        }
    }
#endif

    {
        // a child that still runs can be ended, and then waited for
        waiting_child c = start_waiting(exe);

        HPX_TEST(!hpx::process::wait_for_exit_for(
            *c.child, std::chrono::milliseconds(50))
                .has_value());

        hpx::process::terminate(*c.child);

        hpx::error_code ec;
        std::optional<int> const ended = hpx::process::wait_for_exit_for(
            *c.child, std::chrono::seconds(60), ec);
        HPX_TEST(!ec);
        HPX_TEST(ended.has_value());
        if (ended)
        {
            HPX_TEST_NEQ(*ended, child_exit_code);
        }
    }

    {
        // a wait as long as the clock allows doesn't overflow
        waiting_child c = start_waiting(exe);
        c.release.reset();
        std::optional<int> const code = hpx::process::wait_for_exit_for(
            *c.child, (std::chrono::seconds::max) ());
        HPX_TEST(code.has_value());
    }

    {
        // a time of zero or less doesn't wait (and doesn't overflow), but
        // still sees a child that has exited
        waiting_child c = start_waiting(exe);
        HPX_TEST(!hpx::process::wait_for_exit_for(
            *c.child, (std::chrono::seconds::min) ())
                .has_value());
        HPX_TEST(
            !hpx::process::wait_for_exit_for(*c.child, std::chrono::seconds(0))
                .has_value());

        // after its release the child exits: looked at without waiting,
        // until it has (for at most a minute)
        c.release.reset();
        std::optional<int> code;
        for (int i = 0; i != 6000 && !code; ++i)
        {
            code = hpx::process::wait_for_exit_for(
                *c.child, (std::chrono::seconds::min) ());
            if (!code)
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        HPX_TEST(code.has_value());
        if (code)
        {
            HPX_TEST_EQ(*code, child_exit_code);
        }
    }

    return hpx::util::report_errors();
}
