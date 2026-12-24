//  Copyright (c) 2026 Arpit Singh
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/modules/process_local.hpp>
#include <hpx/modules/testing.hpp>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include <linux/filter.h>
#include <linux/seccomp.h>
#include <poll.h>
#include <sys/prctl.h>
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

// With no_pidfd_wait, waitid(P_PIDFD) fails as well: Linux 5.3 doesn't know it
// (EINVAL), and a seccomp filter may deny it.
void test_group_probe_failure(int expected_error, bool no_pidfd_wait = false)
{
#if defined(SYS_pidfd_send_signal)
    std::cout.flush();
    std::cerr.flush();
    pid_t const worker = ::fork();
    HPX_TEST(worker >= 0);
    if (worker == 0)
    {
        // the lower half of the first argument, P_PIDFD is 3
        constexpr unsigned id_type_offset = offsetof(seccomp_data, args) +
            (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__ ? sizeof(__u32) : 0);
        unsigned const wait_call =
            no_pidfd_wait ? static_cast<unsigned>(SYS_waitid) : ~0U;
        sock_filter filters[] = {
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_pidfd_send_signal, 3, 0),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, wait_call, 0, 3),
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, id_type_offset),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 3, 0, 1),
            BPF_STMT(BPF_RET | BPF_K,
                SECCOMP_RET_ERRNO | static_cast<unsigned>(expected_error)),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)};
        sock_fprog const program{7, filters};
        HPX_TEST_EQ(::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0), 0);
        int const installed =
            ::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program);
        HPX_TEST_EQ(installed, 0);
        if (installed != 0)
            ::_exit(hpx::util::report_errors());

        HPX_TEST_EQ(::syscall(SYS_pidfd_send_signal, -1, 0, nullptr, 4U), -1);
        HPX_TEST_EQ(errno, expected_error);
        hpx::process::process_group group;
        auto const child =
            hpx::process::execute(hpx::process::run_exe("/bin/sleep"),
                hpx::process::set_args(std::vector<std::string>{"sleep", "60"}),
                hpx::process::start_in_group(group),
                hpx::process::throw_on_error());

        // The group always keeps the pidfd, also if the kernel can't signal
        // groups through it (EINVAL).
        std::int64_t const target = child.handle->group_target(child.pid);
        HPX_TEST_NEQ(target, static_cast<std::int64_t>(child.pid));
        HPX_TEST(group.running());
        group.kill();
        auto const exited =
            hpx::process::wait_for_exit_for(child, std::chrono::seconds(2));
        HPX_TEST(exited.has_value());
        if (!exited)
        {
            ::kill(child.pid, SIGKILL);
            while (::waitpid(child.pid, nullptr, 0) == -1 && errno == EINTR)
            {
            }
        }

        // The child was collected. Its id may belong to another group now, it
        // must not be signaled anymore: use the id of a group that exists.
        // This can't be checked without P_PIDFD.
        if (!no_pidfd_wait)
        {
            ::setpgid(0, 0);
            std::int64_t const reused =
                (target & ~std::int64_t(0xffffffff)) | ::getpid();
            HPX_TEST_EQ(hpx::process::process_handle::pid_handle::signal_group(
                            reused, 0),
                -1);
            HPX_TEST_EQ(errno, ESRCH);
        }
        HPX_TEST(!group.running());
        ::_exit(hpx::util::report_errors());
    }
    if (worker > 0)
    {
        int status = 0;
        pid_t collected;
        do
        {
            collected = ::waitpid(worker, &status, 0);
        } while (collected == -1 && errno == EINTR);
        HPX_TEST_EQ(collected, worker);
        HPX_TEST(WIFEXITED(status));
        HPX_TEST_EQ(WEXITSTATUS(status), 0);
        std::cout << "Group probe error " << expected_error
                  << ": isolated test exit=" << WEXITSTATUS(status) << ".\n";
    }
#endif
}

struct throw_on_fork_success
  : hpx::process::posix::initializers::initializer_base
{
    pid_t& pid;

    template <typename Executor>
    void on_fork_success(Executor& e) const
    {
        pid = e.child_pid;
        throw std::runtime_error("launch refused by the test");
    }
};

// A filter that lets the probe (signal 0) pass, but denies all real signals
void test_signal_denied(int expected_error)
{
#if defined(SYS_pidfd_send_signal)
    std::cout.flush();
    std::cerr.flush();
    pid_t const worker = ::fork();
    HPX_TEST(worker >= 0);
    if (worker == 0)
    {
        // a cleanup that waits forever fails the test
        ::alarm(30);

        // the signal is the second argument, look at its lower half
        constexpr unsigned sig_offset = offsetof(seccomp_data, args) +
            sizeof(__u64) +
            (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__ ? sizeof(__u32) : 0);
        sock_filter filters[] = {
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_pidfd_send_signal, 0, 3),
            BPF_STMT(BPF_LD | BPF_W | BPF_ABS, sig_offset),
            BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0, 1, 0),
            BPF_STMT(BPF_RET | BPF_K,
                SECCOMP_RET_ERRNO | static_cast<unsigned>(expected_error)),
            BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW)};
        sock_fprog const program{6, filters};
        HPX_TEST_EQ(::prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0), 0);
        int const installed =
            ::prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program);
        HPX_TEST_EQ(installed, 0);
        if (installed != 0)
            ::_exit(hpx::util::report_errors());

        auto const sleep = [](auto&&... inits) {
            return hpx::process::execute(hpx::process::run_exe("/bin/sleep"),
                hpx::process::set_args(std::vector<std::string>{"sleep", "60"}),
                inits...);
        };

        // the group
        {
            hpx::process::process_group group;
            auto const child = sleep(hpx::process::start_in_group(group),
                hpx::process::throw_on_error());
            HPX_TEST(group.running());
            group.kill();
            auto const exited =
                hpx::process::wait_for_exit_for(child, std::chrono::seconds(5));
            HPX_TEST(exited.has_value());

            // The child was collected: its id may belong to another process
            // now, it must not be signaled anymore.
            HPX_TEST_EQ(child.handle->signal(::getpid(), SIGKILL), -1);
            HPX_TEST_EQ(errno, ESRCH);
        }

        // the child alone
        {
            auto const child = sleep(hpx::process::throw_on_error());
            HPX_TEST_EQ(child.handle->signal(child.pid, SIGKILL), 0);
            HPX_TEST(
                hpx::process::wait_for_exit_for(child, std::chrono::seconds(5))
                    .has_value());
        }

        // the cleanup of a failed launch
        {
            pid_t pid = -1;
            bool caught = false;
            try
            {
                sleep(throw_on_fork_success{{}, pid});
            }
            catch (std::runtime_error const&)
            {
                caught = true;
            }
            HPX_TEST(caught);
            HPX_TEST(pid > 0);
            HPX_TEST_EQ(::waitpid(-1, nullptr, WNOHANG), -1);
            HPX_TEST_EQ(errno, ECHILD);
        }
        ::_exit(hpx::util::report_errors());
    }
    if (worker > 0)
    {
        int status = 0;
        pid_t collected;
        do
        {
            collected = ::waitpid(worker, &status, 0);
        } while (collected == -1 && errno == EINTR);
        HPX_TEST_EQ(collected, worker);
        HPX_TEST(WIFEXITED(status));
        HPX_TEST_EQ(WEXITSTATUS(status), 0);
    }
#else
    HPX_UNUSED(expected_error);
#endif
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
    test_group_probe_failure(EPERM);
    test_group_probe_failure(ENOSYS);
    test_group_probe_failure(EINVAL);
    test_group_probe_failure(EINVAL, true);
    test_group_probe_failure(EPERM, true);
    test_signal_denied(EPERM);
    test_signal_denied(ENOSYS);
#endif
    return hpx::util::report_errors();
}
