//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// A launch by hpx::process::execute that fails leaves nothing behind:
//  - if an initializer throws from its on_fork_setup, the pipe that
//    throw_on_error has opened in its own on_fork_setup before is closed,
//    although the executor neither forks nor calls on_fork_error then;
//  - if an initializer throws from its on_fork_success, the child, which the
//    caller gets no handle of, is ended and collected;
//  - every initializer gets on_launch_error once, whichever way the launch
//    fails, and none gets it if the launch succeeds.

#include <hpx/modules/errors.hpp>
#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include <cerrno>
#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>

#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace process = hpx::process;

namespace {

    // A program that does nothing and succeeds, on every POSIX system:
    // /bin/true isn't there on macOS (it is /usr/bin/true), /bin/sh is.
    constexpr char const* true_exe = "/bin/sh";

    std::vector<std::string> true_args()
    {
        return {"sh", "-c", "exit 0"};
    }

    // the lowest file descriptor that is free: it grows if a launch leaves a
    // descriptor open
    int lowest_free_fd()
    {
        int const fd = ::dup(0);
        HPX_TEST(fd != -1);
        if (fd != -1)
            ::close(fd);
        return fd;
    }

    // an initializer after throw_on_error throws from its on_fork_setup, as
    // wait_on_latch of the process component does if its name is taken
    void test_failed_setup_closes_pipe()
    {
        int const before = lowest_free_fd();
        for (int i = 0; i != 10; ++i)
        {
            bool caught = false;
            try
            {
                process::execute(process::run_exe(true_exe),
                    process::set_args(true_args()), process::throw_on_error(),
                    process::on_fork_setup(
                        [](auto&) { throw std::runtime_error("setup"); }));
            }
            catch (std::runtime_error const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
        }
        HPX_TEST_EQ(lowest_free_fd(), before);
    }

    // An initializer throws from its on_fork_success, before throw_on_error
    // and after it: the child has been ended and collected once execute has
    // thrown (waitpid finds no such child anymore). It would run for a minute.
    void test_failed_success_ends_child(bool handler_first)
    {
        pid_t child_pid = -1;
        auto const fail = process::on_fork_success([&](auto& e) {
            child_pid = e.child_pid;
            throw std::runtime_error("success");
        });
        auto const exe = process::run_exe("/bin/sleep");
        auto const args =
            process::set_args(std::vector<std::string>{"sleep", "60"});

        auto const start = std::chrono::steady_clock::now();
        bool caught = false;
        try
        {
            if (handler_first)
                process::execute(exe, args, process::throw_on_error(), fail);
            else
                process::execute(exe, args, fail, process::throw_on_error());
        }
        catch (std::runtime_error const&)
        {
            caught = true;
        }
        HPX_TEST(caught);
        HPX_TEST(child_pid > 0);
        HPX_TEST(std::chrono::steady_clock::now() - start <
            std::chrono::seconds(30));

        if (child_pid > 0)
        {
            errno = 0;
            pid_t const result = ::waitpid(child_pid, nullptr, WNOHANG);
            HPX_TEST_EQ(result, -1);
            HPX_TEST_EQ(errno, ECHILD);

            // don't leave the child behind if it is still there
            if (result == 0)
            {
                ::kill(child_pid, SIGKILL);
                ::waitpid(child_pid, nullptr, 0);
            }
        }
    }

    // An initializer that counts the calls of its on_launch_error, and of
    // its on_fork_setup (to show that on_launch_error is called also for an
    // initializer whose setup didn't run). Copies count on the same counters.
    struct counting_initializer : process::posix::initializers::initializer_base
    {
        int* setups;
        int* launch_errors;

        template <typename PosixExecutor>
        void on_fork_setup(PosixExecutor&) const
        {
            ++*setups;
        }

        template <typename PosixExecutor>
        void on_launch_error(PosixExecutor&) const noexcept
        {
            ++*launch_errors;
        }
    };

    // on_launch_error is called once for every initializer if the launch
    // fails, and never if it succeeds
    void test_on_launch_error()
    {
        // the program doesn't exist: throw_on_error throws from its
        // on_fork_success
        {
            int setups = 0;
            int errors = 0;
            bool caught = false;
            try
            {
                process::execute(process::run_exe("/nonexistent/program"),
                    process::set_args(std::vector<std::string>{"program"}),
                    counting_initializer{{}, &setups, &errors},
                    process::throw_on_error());
            }
            catch (hpx::exception const& e)
            {
                caught = true;
                HPX_TEST(e.get_error() == hpx::error::kernel_error);
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(setups, 1);
            HPX_TEST_EQ(errors, 1);
        }

        // an initializer before this one throws from its on_fork_setup: the
        // setup of this one doesn't run, its on_launch_error does
        {
            int setups = 0;
            int errors = 0;
            bool caught = false;
            try
            {
                process::execute(process::run_exe(true_exe),
                    process::set_args(true_args()),
                    process::on_fork_setup(
                        [](auto&) { throw std::runtime_error("setup"); }),
                    counting_initializer{{}, &setups, &errors},
                    process::throw_on_error());
            }
            catch (std::runtime_error const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST_EQ(setups, 0);
            HPX_TEST_EQ(errors, 1);
        }

        // a launch that succeeds
        {
            int setups = 0;
            int errors = 0;
            process::process_handle c = process::execute(
                process::run_exe(true_exe), process::set_args(true_args()),
                counting_initializer{{}, &setups, &errors},
                process::throw_on_error());
            HPX_TEST_EQ(process::wait_for_exit(c), 0);
            HPX_TEST_EQ(setups, 1);
            HPX_TEST_EQ(errors, 0);
        }
    }
}    // namespace

int main()
{
    test_failed_setup_closes_pipe();
    test_failed_success_ends_child(false);
    test_failed_success_ends_child(true);
    test_on_launch_error();

    return hpx::util::report_errors();
}
