//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/process_local/posix/process_group.hpp>

#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstddef>
#include <mutex>
#include <thread>

#include <fcntl.h>
#include <signal.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#include <sys/types.h>
#include <unistd.h>

namespace hpx::process::posix {

    namespace {

        // The groups whose child runs. A SIGINT (Ctrl-C at the terminal),
        // SIGTERM or SIGHUP that ends this process is passed on to them, as
        // they would get it without a group of their own.
        // Each occupied slot holds a positive process group id or, on Linux
        // with pidfd group signaling, a descriptor encoded as -1 - fd.
        constexpr std::size_t max_running_groups = 64;
        std::atomic<pid_t> running_groups[max_running_groups] = {};
        static_assert(std::atomic<pid_t>::is_always_lock_free);

        std::atomic<unsigned> handlers{0};
        static_assert(std::atomic<unsigned>::is_always_lock_free);

        int signal_group(pid_t target, int sig) noexcept
        {
#if defined(__linux__) && defined(SYS_pidfd_send_signal)
            if (target < 0)
            {
                int const fd = -(target + 1);
                return static_cast<int>(
                    ::syscall(SYS_pidfd_send_signal, fd, sig, nullptr, 4U));
            }
#endif
            return ::kill(-target, sig);
        }

        // Only lock-free atomics and async-signal-safe syscalls.
        void pass_on_to_groups(int sig)
        {
            ++handlers;
            for (std::atomic<pid_t>& group : running_groups)
            {
                pid_t const pgid = group.load();
                if (pgid != 0)
                    signal_group(pgid, sig);
            }
            --handlers;
            // the signal's default action (SA_RESETHAND has restored it)
            ::kill(::getpid(), sig);
        }

        // where this process has these signals at their default action (an
        // ignored or handled one is left as it is)
        void pass_signals_on_to_groups()
        {
            static std::once_flag once;
            std::call_once(once, [] {
                for (int const sig : {SIGINT, SIGTERM, SIGHUP})
                {
                    struct sigaction current = {};
                    if (::sigaction(sig, nullptr, &current) != 0 ||
                        current.sa_handler != SIG_DFL)
                    {
                        continue;
                    }
                    struct sigaction pass_on = {};
                    pass_on.sa_handler = &pass_on_to_groups;
                    sigemptyset(&pass_on.sa_mask);
                    pass_on.sa_flags = SA_RESETHAND;
                    ::sigaction(sig, &pass_on, nullptr);
                }
            });
        }
    }    // namespace

    process_group::process_group()
    {
        pass_signals_on_to_groups();
    }

    process_group::~process_group()
    {
        abandon();
    }

    // The child leads a group of its own (set by both the child and the
    // parent, so that it is set before either goes on). The group is in
    // the background of the terminal, if there is one, where reading the
    // terminal stops a process (SIGTTIN), and so does writing to it if the
    // terminal says so (tostop, SIGTTOU): the child reads /dev/null instead
    // of a terminal, and ignores SIGTTOU (as what it starts does).
    void process_group::setup_child() noexcept
    {
        ::setpgid(0, 0);
        if (::isatty(STDIN_FILENO))
        {
            int const fd = ::open("/dev/null", O_RDONLY);
            if (fd > STDIN_FILENO)
            {
                ::dup2(fd, STDIN_FILENO);
                ::close(fd);
            }
        }
        struct sigaction ignore = {};
        ignore.sa_handler = SIG_IGN;
        sigemptyset(&ignore.sa_mask);
        ::sigaction(SIGTTOU, &ignore, nullptr);
    }

    void process_group::started(pid_t pid) noexcept
    {
        if (pid <= 0)
            return;
        ::setpgid(pid, pid);
#if defined(__linux__)
        target_ = handle_->group_target(pid);
#else
        target_ = pid;
#endif
        if (target_ == 0)
            return;
        for (std::atomic<pid_t>& group : running_groups)
        {
            pid_t none = 0;
            if (group.compare_exchange_strong(none, target_))
            {
                slot_ = &group;
                break;
            }
        }
    }

    // Forgets the group of a child whose launch failed, see
    // start_in_group_::on_launch_error: no signal reaches it anymore, neither
    // from this object nor passed on to the groups.
    void process_group::abandon() noexcept
    {
        if (slot_ != nullptr)
        {
            slot_->store(0);
            slot_ = nullptr;
#if defined(__linux__)
            // A handler may already have loaded this fd. Keep it open until
            // the syscall finishes, so descriptor reuse cannot retarget it.
            while (target_ < 0 && handlers.load() != 0)
                std::this_thread::yield();
#endif
        }
        target_ = 0;
#if defined(__linux__)
        handle_.reset();
#endif
    }

    // The group's id is the child's pid: neither can be another process's
    // while the child hasn't been collected (wait_for_exit).
    void process_group::terminate() const noexcept
    {
        if (target_ != 0)
            signal_group(target_, SIGTERM);
    }

    void process_group::kill() const noexcept
    {
        if (target_ != 0)
            signal_group(target_, SIGKILL);
    }

    // (a child that has exited but hasn't been collected yet still counts)
    bool process_group::running() const noexcept
    {
        return target_ != 0 &&
            !(signal_group(target_, 0) == -1 && errno == ESRCH);
    }
}    // namespace hpx::process::posix

#endif
