//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_WINDOWS)
#include <hpx/modules/errors.hpp>
#include <hpx/process_local/windows/process_group.hpp>

#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <vector>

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
        for (HANDLE const h : stopped_)
            ::CloseHandle(h);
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

    // The processes of the job are opened before it is terminated, so that
    // running() can wait for them to be gone (signaled: their handles are
    // closed then). A process started meanwhile is terminated as well, and
    // counted by the job until it has exited.
    void process_group::stop() const noexcept
    {
        std::lock_guard<std::mutex> lock(mtx_);
        try
        {
            // a list for 64 processes, or as many as the job has
            std::vector<std::byte> buffer;
            DWORD count = 64;
            while (true)
            {
                buffer.resize(sizeof(JOBOBJECT_BASIC_PROCESS_ID_LIST) +
                    count * sizeof(ULONG_PTR));
                auto* const list =
                    reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST*>(
                        buffer.data());
                if (::QueryInformationJobObject(job_,
                        JobObjectBasicProcessIdList, list,
                        static_cast<DWORD>(buffer.size()), nullptr))
                {
                    break;
                }
                if (::GetLastError() != ERROR_MORE_DATA ||
                    list->NumberOfAssignedProcesses <= count)
                {
                    buffer.clear();
                    break;
                }
                count = list->NumberOfAssignedProcesses;
            }

            if (!buffer.empty())
            {
                auto const* const list =
                    reinterpret_cast<JOBOBJECT_BASIC_PROCESS_ID_LIST const*>(
                        buffer.data());
                stopped_.reserve(
                    stopped_.size() + list->NumberOfProcessIdsInList);
                for (DWORD i = 0; i != list->NumberOfProcessIdsInList; ++i)
                {
                    HANDLE const h = ::OpenProcess(
                        SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE,
                        static_cast<DWORD>(list->ProcessIdList[i]));
                    if (h == nullptr)
                        continue;    // gone already
                    // a process that ended may have left its id to another
                    // one, which isn't waited for
                    BOOL in_job = FALSE;
                    if (::IsProcessInJob(h, job_, &in_job) && in_job)
                        stopped_.push_back(h);
                    else
                        ::CloseHandle(h);
                }
            }
        }
        catch (...)
        {
            // without the handles running() goes by the job's count only
        }
        ::TerminateJobObject(job_, EXIT_FAILURE);
    }

    void process_group::terminate() const noexcept
    {
        stop();
    }

    // a terminated job ends all of its processes
    void process_group::kill() const noexcept
    {
        stop();
    }

    bool process_group::running() const noexcept
    {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info = {};
        if (::QueryInformationJobObject(job_,
                JobObjectBasicAccountingInformation, &info, sizeof(info),
                nullptr) &&
            info.ActiveProcesses != 0)
        {
            return true;
        }

        // a process of the job that was terminated runs until it is
        // signaled, which is once its handles are closed
        std::lock_guard<std::mutex> lock(mtx_);
        for (HANDLE const h : stopped_)
        {
            if (::WaitForSingleObject(h, 0) == WAIT_TIMEOUT)
                return true;
        }
        return false;
    }
}    // namespace hpx::process::windows

#endif
