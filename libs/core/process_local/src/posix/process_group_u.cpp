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
#include <initializer_list>
#include <mutex>

#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <unistd.h>

namespace hpx::process::posix {

    namespace {

        // The groups whose child runs. A SIGINT (Ctrl-C at the terminal),
        // SIGTERM or SIGHUP that ends this process is passed on to them, as
        // they would get it without a group of their own.
        constexpr std::size_t max_running_groups = 64;
        std::atomic<pid_t> running_groups[max_running_groups] = {};
        static_assert(std::atomic<pid_t>::is_always_lock_free);

        // (async-signal-safe: lock-free atomics, kill)
        void pass_on_to_groups(int sig)
        {
            for (std::atomic<pid_t>& group : running_groups)
            {
                pid_t const pgid = group.load();
                if (pgid > 0)
                    ::kill(-pgid, sig);
            }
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
        if (slot_ != nullptr)
            slot_->store(0);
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
        pgid_ = pid;
        ::setpgid(pid, pid);
        for (std::atomic<pid_t>& group : running_groups)
        {
            pid_t none = 0;
            if (group.compare_exchange_strong(none, pid))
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
            // relaxed: the slot only holds the id, it publishes no other data
            slot_->store(0, std::memory_order_relaxed);
            slot_ = nullptr;
        }
        pgid_ = -1;
    }

    // The group's id is the child's pid: neither can be another process's
    // while the child hasn't been collected (wait_for_exit).
    void process_group::terminate() const noexcept
    {
        if (pgid_ > 0)
            ::kill(-pgid_, SIGTERM);
    }

    void process_group::kill() const noexcept
    {
        if (pgid_ > 0)
            ::kill(-pgid_, SIGKILL);
    }

    // (a child that has exited but hasn't been collected yet still counts)
    bool process_group::running() const noexcept
    {
        return pgid_ > 0 && !(::kill(-pgid_, 0) == -1 && errno == ESRCH);
    }
}    // namespace hpx::process::posix

#endif
