//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>
#include <hpx/process_local/windows/process_group.hpp>

#include <cstdlib>

#include <windows.h>

namespace hpx::process::windows {

    process_group::process_group()
      : job_(::CreateJobObjectW(nullptr, nullptr))
    {
        if (job_ == nullptr)
        {
            HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                "process::process_group", "CreateJobObject() failed");
        }
    }

    process_group::~process_group()
    {
        ::CloseHandle(job_);
    }

    void process_group::started(PROCESS_INFORMATION& info) const
    {
        if (::AssignProcessToJobObject(job_, info.hProcess) &&
            ::ResumeThread(info.hThread) != DWORD(-1))
        {
            return;
        }

        // (a job this process runs in may forbid it) the child hasn't run:
        // it is ended, and its handles are closed, as no child is returned
        ::TerminateProcess(info.hProcess, EXIT_FAILURE);
        ::WaitForSingleObject(info.hProcess, INFINITE);
        ::CloseHandle(info.hThread);
        ::CloseHandle(info.hProcess);
        info.hThread = INVALID_HANDLE_VALUE;
        info.hProcess = INVALID_HANDLE_VALUE;
        HPX_THROW_EXCEPTION(hpx::error::invalid_status,
            "process::start_in_group",
            "the child can't be put into the group's job object");
    }

    void process_group::terminate() const noexcept
    {
        ::TerminateJobObject(job_, EXIT_FAILURE);
    }

    // a terminated job ends all of its processes
    void process_group::kill() const noexcept
    {
        ::TerminateJobObject(job_, EXIT_FAILURE);
    }

    bool process_group::running() const noexcept
    {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info = {};
        return ::QueryInformationJobObject(job_,
                   JobObjectBasicAccountingInformation, &info, sizeof(info),
                   nullptr) &&
            info.ActiveProcesses != 0;
    }
}    // namespace hpx::process::windows

#endif
