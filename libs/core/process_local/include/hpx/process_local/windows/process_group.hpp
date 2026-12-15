//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/process_local/windows/initializers/initializer_base.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <mutex>
#include <vector>
#endif

#include <windows.h>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::process::windows {

    // A child and everything it starts: the child runs in a job object (see
    // process_group.hpp for the details).
    HPX_CXX_CORE_EXPORT class HPX_CORE_EXPORT process_group
    {
    public:
        process_group();
        ~process_group();

        process_group(process_group const&) = delete;
        process_group& operator=(process_group const&) = delete;

        // the initializer of execute that starts the child in the job: it
        // starts suspended and is resumed once it is in the job, so that
        // nothing it starts can escape
        class start_in_group_ : public initializers::initializer_base
        {
        public:
            explicit start_in_group_(process_group& group) noexcept
              : group_(&group)
            {
            }

            template <typename WindowsExecutor>
            void on_CreateProcess_setup(WindowsExecutor& e) const noexcept
            {
                e.creation_flags |= CREATE_SUSPENDED;
            }

            template <typename WindowsExecutor>
            void on_CreateProcess_success(WindowsExecutor& e) const
            {
                group_->started(e.proc_info);
            }

        private:
            process_group* group_;
        };

        void terminate() const noexcept;
        void kill() const noexcept;
        [[nodiscard]] bool running() const noexcept;

    private:
        // puts the child into the job and resumes it; a child that can't be
        // is ended, and the launch fails (throws)
        void started(PROCESS_INFORMATION& info) const;

        // terminates the job, keeping a handle of each of its processes
        void stop() const noexcept;

        HANDLE job_;

        // The processes of the job when it was terminated. A process leaves
        // the job's count of active processes before its handles are closed
        // (and before it is signaled), so the count alone may say that
        // nothing runs while a process still holds the child's output open.
        mutable std::mutex mtx_;
        mutable std::vector<HANDLE> stopped_;
    };

    HPX_CXX_CORE_EXPORT inline process_group::start_in_group_ start_in_group(
        process_group& group) noexcept
    {
        return process_group::start_in_group_(group);
    }
}    // namespace hpx::process::windows

#include <hpx/config/warnings_suffix.hpp>

#endif
