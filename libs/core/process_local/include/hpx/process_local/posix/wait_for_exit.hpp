// Copyright (c) 2006, 2007 Julio M. Merino Vidal
// Copyright (c) 2008 Ilya Sokolov, Boris Schaeling
// Copyright (c) 2009 Boris Schaeling
// Copyright (c) 2010 Felipe Tanus, Boris Schaeling
// Copyright (c) 2011, 2012 Jeff Flinn, Boris Schaeling
// Copyright (c) 2016 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#endif
#include <cerrno>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <optional>
#include <thread>
#endif

#include <sys/types.h>
#include <sys/wait.h>

namespace hpx::process::posix {

    namespace detail {

        // whether a status of waitpid(2) says the child has ended: it exited,
        // or a signal ended it (not only stopped or continued it)
        inline bool has_ended(int status) noexcept
        {
            return WIFEXITED(status) || WIFSIGNALED(status);
        }

        // the exit code of an ended child: a child ended by a signal
        // (terminate, a crash) exits with 128 + the signal's number, as in a
        // shell
        inline int exit_code_of(int status) noexcept
        {
            return WIFEXITED(status) ? WEXITSTATUS(status) :
                                       128 + WTERMSIG(status);
        }

        // waits until the child has ended; -1 (errno set) if waitpid fails
        inline pid_t wait_until_ended(pid_t pid, int& status) noexcept
        {
            pid_t ret;
            do
            {
                ret = ::waitpid(pid, &status, 0);
            } while ((ret == -1 && errno == EINTR) ||
                (ret != -1 && !has_ended(status)));
            return ret;
        }
    }    // namespace detail

    HPX_CXX_CORE_EXPORT template <class Process>
    inline int wait_for_exit(Process const& p)
    {
        int status = 0;
        if (detail::wait_until_ended(p.pid, status) == -1)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::wait_for_exit", "waitpid(2) failed");
        }
        return detail::exit_code_of(status);
    }

    HPX_CXX_CORE_EXPORT template <class Process>
    inline int wait_for_exit(Process const& p, hpx::error_code& ec)
    {
        int status = 0;
        if (detail::wait_until_ended(p.pid, status) == -1)
        {
            HPX_THROWS_IF(ec, hpx::error::invalid_status,
                "process::wait_for_exit", "waitpid(2) failed");
            return -1;
        }

        ec = hpx::make_success_code();
        return detail::exit_code_of(status);
    }

    // Waits until the child has exited, without collecting it (waitid(2)
    // with WNOWAIT): until wait_for_exit collects it, its pid (and the id
    // of a process group it leads) can't be reused. False if waiting failed.
    HPX_CXX_CORE_EXPORT template <class Process>
    bool wait_until_exited(Process const& p) noexcept
    {
        while (true)
        {
            siginfo_t info{};
            if (::waitid(P_PID, static_cast<id_t>(p.pid), &info,
                    WEXITED | WNOWAIT) == 0)
            {
                return true;
            }
            if (errno != EINTR)
                return false;
        }
    }

    // Waits at most rel_time for the child to exit: its exit code, or none
    // if it still runs. waitpid(2) has no timeout, so this polls it,
    // sleeping in between (100 us at first, doubled up to 10 ms).
    HPX_CXX_CORE_EXPORT template <class Process, typename Rep, typename Period>
    std::optional<int> wait_for_exit_for(Process const& p,
        std::chrono::duration<Rep, Period> const& rel_time,
        hpx::error_code& ec = hpx::throws)
    {
        using clock = std::chrono::steady_clock;
        // no wait (but one look) for a time of zero or less, and a wait too
        // long for the clock waits for as long as it can: both decided
        // before the conversion to the clock's duration (the comparison and
        // the conversion go through double, which doesn't overflow, whatever
        // the duration's period)
        auto const start = clock::now();
        auto const longest = (clock::time_point::max) () - start;
        auto const deadline = rel_time <= rel_time.zero() ?
            start :
            std::chrono::duration<double>(rel_time) >=
                std::chrono::duration<double>(longest) ?
            (clock::time_point::max) () :
            start +
                std::chrono::duration_cast<clock::duration>(
                    std::chrono::duration<double>(rel_time));
        std::chrono::microseconds pause(100);

        while (true)
        {
            int status = 0;
            pid_t const ret = ::waitpid(p.pid, &status, WNOHANG);
            if (ret == -1)
            {
                if (errno == EINTR)
                    continue;

                HPX_THROWS_IF(ec, hpx::error::invalid_status,
                    "process::wait_for_exit_for", "waitpid(2) failed");
                return std::nullopt;
            }

            if (ret == p.pid && detail::has_ended(status))
            {
                if (&ec != &hpx::throws)
                    ec = hpx::make_success_code();
                return detail::exit_code_of(status);
            }

            // still running (or only stopped or continued)
            auto const now = clock::now();
            if (now >= deadline)
            {
                if (&ec != &hpx::throws)
                    ec = hpx::make_success_code();
                return std::nullopt;
            }

            std::this_thread::sleep_for(
                (std::min) (std::chrono::duration_cast<clock::duration>(pause),
                    deadline - now));
            pause = (std::min) (pause * 2,
                std::chrono::microseconds(std::chrono::milliseconds(10)));
        }
    }
}    // namespace hpx::process::posix

#endif
