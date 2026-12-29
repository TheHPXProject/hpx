//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if !defined(HPX_WINDOWS)
#if defined(__linux__)
#include <hpx/process_local/posix/child.hpp>
#endif
#include <hpx/process_local/posix/initializers/initializer_base.hpp>

#include <cstdint>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <memory>
#endif

#include <sys/types.h>

namespace hpx::process::posix {

    // A child and everything it starts: the child leads a process group of
    // its own (see process_group.hpp for the details).
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT process_group
    {
    public:
        process_group();
        ~process_group();

        process_group(process_group const&) = delete;
        process_group& operator=(process_group const&) = delete;

        // the initializer of execute that starts the child in the group
        class start_in_group_ : public initializers::initializer_base
        {
        public:
            explicit start_in_group_(process_group& group) noexcept
              : group_(&group)
            {
            }

            // in the child, between fork and exec
            template <class PosixExecutor>
            void on_exec_setup(PosixExecutor&) const noexcept
            {
                process_group::setup_child();
            }

            template <class PosixExecutor>
            void on_fork_success(PosixExecutor& e) const noexcept
            {
                if (group_->target_ != 0)
                    return;
#if defined(__linux__)
                group_->handle_ = e.child_handle;
#endif
                group_->started(e.child_pid);
            }

            // The launch failed after the child was started (another
            // initializer threw), and the executor has ended and collected
            // the child: its id, which is the group's, may be reused from
            // now on. The group must not signal it anymore.
            template <class PosixExecutor>
            void on_launch_error(PosixExecutor&) const noexcept
            {
                group_->abandon();
            }

        private:
            process_group* group_;
        };

        void terminate() const noexcept;
        void kill() const noexcept;
        [[nodiscard]] bool running() const noexcept;

    private:
        // only async-signal-safe calls
        static void setup_child() noexcept;
        void started(pid_t pid) noexcept;
        void abandon() noexcept;

#if defined(__linux__)
        std::shared_ptr<child::pid_handle> handle_;
#endif
        // the group id, with the pidfd on Linux (see pid_handle::group_target)
        std::int64_t target_ = 0;
        // where the group is registered for the signals passed on to it
        std::atomic<std::int64_t>* slot_ = nullptr;
    };

    HPX_CXX_CORE_EXPORT inline process_group::start_in_group_ start_in_group(
        process_group& group) noexcept
    {
        return process_group::start_in_group_(group);
    }
}    // namespace hpx::process::posix

#endif
