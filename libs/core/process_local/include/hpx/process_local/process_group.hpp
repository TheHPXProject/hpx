//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/process_local/process_group.hpp
/// \page hpx::process::process_group, hpx::process::start_in_group
/// \headerfile hpx/modules/process_local.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(DOXYGEN)

namespace hpx::process {

    /// A child process and everything it starts, so that all of it can be
    /// stopped at once, also what the child leaves running when it exits.
    /// A group holds one child, started with the initializer
    /// \a hpx::process::start_in_group.
    ///
    /// On POSIX systems the child leads a process group of its own. That
    /// group is in the background of the terminal, if there is one: the
    /// child reads /dev/null instead of a terminal, and ignores SIGTTOU, so
    /// that neither reading nor writing the terminal stops it. A SIGINT
    /// (Ctrl-C at the terminal), SIGTERM or SIGHUP that ends this process
    /// is passed on to the groups whose child runs, as they would get it
    /// without a group of their own (where this process has the signal at
    /// its default action). The group's id is the child's pid: the group
    /// can be signaled until \a hpx::process::wait_for_exit has collected
    /// the child (\a hpx::process::wait_until_exited waits for the child
    /// without collecting it). Linux 6.9 and newer can send group signals
    /// through a pidfd, preserving the group's identity even when another
    /// part of the application collects the child. Earlier kernels can't
    /// signal the group anymore once the child was collected, stop the group
    /// before that. The same holds for newer kernels if a seccomp filter
    /// denies signals through the pidfd.
    ///
    /// On Windows the child runs in a job object: it starts suspended and
    /// is resumed once it is in the job, so that nothing it starts can
    /// escape.
    class process_group
    {
    public:
        /// \throws hpx::exception on Windows if no job object can be had.
        process_group();

        /// Asks everything of the group to stop: SIGTERM to the process
        /// group on POSIX systems; the job object is terminated on Windows.
        void terminate() const noexcept;

        /// Stops everything of the group: SIGKILL to the process group on
        /// POSIX systems; the job object is terminated on Windows.
        void kill() const noexcept;

        /// Whether anything of the group runs (on POSIX systems a child
        /// that has exited but hasn't been collected still counts; on
        /// Windows a process of the terminated job counts until it has
        /// ended, its handles closed, as it leaves the job's count of active
        /// processes before that). Returns false if the group can't be
        /// signaled anymore because its child was collected (see above), even
        /// if other processes of the group still run.
        bool running() const noexcept;
    };

    /// The initializer of \a hpx::process::execute that starts the child
    /// in the given group (see \a hpx::process::process_group).
    ///
    /// \throws hpx::exception (from \a hpx::process::execute) on Windows if
    ///         the child can't be put into the job object (a job this
    ///         process runs in may forbid it); the child is ended before it
    ///         ran.
    unspecified start_in_group(process_group& group) noexcept;
}    // namespace hpx::process

#else

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/process_group.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using windows::process_group;
    HPX_CXX_CORE_EXPORT using windows::start_in_group;
}    // namespace hpx::process

#else
#include <hpx/process_local/posix/process_group.hpp>

namespace hpx::process {

    HPX_CXX_CORE_EXPORT using posix::process_group;
    HPX_CXX_CORE_EXPORT using posix::start_in_group;
}    // namespace hpx::process

#endif

#endif    // DOXYGEN
