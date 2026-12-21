//  Copyright (c) 2026 Arpet
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cerrno>
#include <csignal>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <poll.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {
    std::atomic<int> poll_error{0};
    std::atomic<int> injected_calls{0};
}    // namespace

// Interpose only the launch handshake; all other polls reach the kernel.
extern "C" HPX_CORE_EXPORT int poll(pollfd* fds, nfds_t count, int timeout)
{
    if (count == 2 && timeout == -1)
    {
        if (int const error = poll_error.exchange(0); error != 0)
        {
            ++injected_calls;
            errno = error;
            return -1;
        }
    }
    timespec const duration{timeout / 1000, (timeout % 1000) * 1000000L};
    return ::ppoll(fds, count, timeout < 0 ? nullptr : &duration, nullptr);
}

void test_poll_failure(int expected_error)
{
    hpx::process::process_handle::pid_handle handle;
    poll_error = expected_error;
    injected_calls = 0;
    pid_t const pid = handle.fork_child();
    int const error = errno;
    if (pid == 0)
    {
        ::pause();
        ::_exit(0);
    }

    HPX_TEST_EQ(injected_calls.load(), 1);
    HPX_TEST_EQ(pid, -1);
    HPX_TEST_EQ(error, expected_error);
    if (pid > 0)
    {
        ::kill(pid, SIGKILL);
        while (::waitpid(pid, nullptr, 0) == -1 && errno == EINTR)
        {
        }
    }

    int status = 0;
    pid_t const remaining = ::waitpid(-1, &status, WNOHANG);
    int const wait_error = errno;
    HPX_TEST_EQ(remaining, -1);
    HPX_TEST_EQ(wait_error, ECHILD);
    std::cout << "Handshake error " << expected_error << ": launch=" << pid
              << ", errno=" << error << ", waitpid=" << remaining
              << ", wait errno=" << wait_error << ", test cleanup=" << (pid > 0)
              << ".\n";
}

void test_failure_resources()
{
    auto const descriptor_count = [] {
        return std::distance(
            std::filesystem::directory_iterator("/proc/self/fd"),
            std::filesystem::directory_iterator());
    };
    auto const before = descriptor_count();
    for (int i = 0; i != 8; ++i)
    {
        test_poll_failure(EINVAL);
        test_poll_failure(ENOMEM);
        HPX_TEST_EQ(descriptor_count(), before);
    }
    std::cout << "Repeated launch failures: descriptors before=" << before
              << ", after=" << descriptor_count() << ".\n";
}

void test_success(bool interrupt = false)
{
    hpx::process::process_handle::pid_handle handle;
    poll_error = interrupt ? EINTR : 0;
    injected_calls = 0;
    pid_t const pid = handle.fork_child();
    if (pid == 0)
        ::_exit(7);
    HPX_TEST(pid > 0);
    HPX_TEST_EQ(injected_calls.load(), interrupt ? 1 : 0);
    if (pid > 0)
    {
        int status = 0;
        pid_t collected;
        do
        {
            collected = ::waitpid(pid, &status, 0);
        } while (collected == -1 && errno == EINTR);
        HPX_TEST_EQ(collected, pid);
        HPX_TEST(WIFEXITED(status));
        HPX_TEST_EQ(WEXITSTATUS(status), 7);
    }
}

struct launch_hooks : hpx::process::posix::initializers::initializer_base
{
    int& fork_errors;
    int& launch_errors;
    int& successes;
    int& observed_error;

    template <typename Executor>
    void on_fork_error(Executor&) const
    {
        observed_error = errno;
        ++fork_errors;
    }

    template <typename Executor>
    void on_launch_error(Executor&) const noexcept
    {
        ++launch_errors;
    }

    template <typename Executor>
    void on_fork_success(Executor&) const
    {
        ++successes;
    }
};

void test_execute_failure()
{
    int fork_errors = 0;
    int launch_errors = 0;
    int successes = 0;
    int observed_error = 0;
    poll_error = ENOMEM;
    injected_calls = 0;
    auto const child = hpx::process::execute(hpx::process::run_exe("/bin/sh"),
        hpx::process::set_args(std::vector<std::string>{"sh", "-c", "exit 7"}),
        launch_hooks{
            {}, fork_errors, launch_errors, successes, observed_error});

    HPX_TEST_EQ(injected_calls.load(), 1);
    HPX_TEST_EQ(child.pid, -1);
    HPX_TEST(!child.handle);
    HPX_TEST_EQ(fork_errors, 1);
    HPX_TEST_EQ(launch_errors, 1);
    HPX_TEST_EQ(successes, 0);
    HPX_TEST_EQ(observed_error, ENOMEM);
    if (child.pid > 0)
        hpx::process::wait_for_exit(child);
    HPX_TEST_EQ(::waitpid(-1, nullptr, WNOHANG), -1);
    HPX_TEST_EQ(errno, ECHILD);
    std::cout << "Public execute: pid=" << child.pid
              << ", fork errors=" << fork_errors
              << ", launch errors=" << launch_errors
              << ", successes=" << successes << ".\n";
}

int main()
{
#if defined(SYS_pidfd_open) && defined(SYS_pidfd_send_signal)
    int const descriptor =
        static_cast<int>(::syscall(SYS_pidfd_open, ::getpid(), 0U));
    if (descriptor == -1)
    {
        HPX_TEST_EQ(errno, ENOSYS);
        return hpx::util::report_errors();
    }
    ::close(descriptor);

    test_poll_failure(EINVAL);
    test_poll_failure(ENOMEM);
    test_failure_resources();
    test_execute_failure();
    test_success();
    test_success(true);
#endif
    return hpx::util::report_errors();
}
