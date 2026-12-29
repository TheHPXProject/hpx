//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#include <hpx/runtime_distributed/detail/startup_limit.hpp>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <mutex>
#include <system_error>
#include <thread>

#if defined(HPX_WINDOWS)
#include <windows.h>
#endif

namespace hpx::detail {

    namespace {

        // Writes why the process ends, but doesn't let that prevent the end:
        // whoever reads stderr may be gone, or not read any more.
        void report(std::chrono::milliseconds const limit) noexcept
        {
#if defined(SIGPIPE)
            // HPX's handler for this signal would abort the process
            std::signal(SIGPIPE, SIG_IGN);
#endif
            try
            {
                // HPX's log may go to the console, which is locality 0, so this
                // is written to stderr only.
                std::packaged_task<void()> write([limit] {
                    std::fprintf(stderr,
                        "hpx: this locality hasn't started within %.3f s "
                        "(hpx.startup_timeout), ending the process with exit "
                        "code %d\n",
                        static_cast<double>(limit.count()) / 1000.0,
                        startup_timeout_exit_code);
                });
                std::future<void> const written = write.get_future();
                std::thread(HPX_MOVE(write)).detach();
                (void) written.wait_for(std::chrono::seconds(1));
            }
            catch (...)    // NOLINT(bugprone-empty-catch)
            {
                // no thread could be started: end without the message
            }
        }

        // Neither shuts down the runtime nor destroys static objects or calls
        // the functions registered for the exit of the process: all of them may
        // wait for what the start is waiting for. Flushing all C streams would
        // wait for a stream another thread has locked; stderr isn't buffered.
        [[noreturn]] void end_process() noexcept
        {
#if defined(HPX_WINDOWS)
            // std::_Exit still notifies all DLLs there
            ::TerminateProcess(
                ::GetCurrentProcess(), startup_timeout_exit_code);
#endif
            std::_Exit(startup_timeout_exit_code);
        }
    }    // namespace

    startup_limit::startup_limit(std::chrono::milliseconds const limit)
    {
        if (limit <= std::chrono::milliseconds(0))
        {
            return;
        }

        try
        {
            thread_ = std::thread([this, limit] { watch(limit); });
        }
        catch (std::system_error const& e)
        {
            // Not passed on: the runtime can't be destroyed yet. It needs more
            // threads anyway, and reports it if it can't start them.
            std::fprintf(stderr,
                "hpx: hpx.startup_timeout has no effect, as no thread could be "
                "started: %s\n",
                e.what());
        }
    }

    startup_limit::~startup_limit()
    {
        started();
        if (thread_.joinable())
        {
            thread_.join();
        }
    }

    void startup_limit::started() noexcept
    {
        {
            std::lock_guard<std::mutex> l(mtx_);
            started_ = true;
        }
        cond_.notify_all();
    }

    void startup_limit::watch(std::chrono::milliseconds const limit)
    {
        std::unique_lock<std::mutex> l(mtx_);
        if (cond_.wait_for(l, limit, [this] { return started_; }))
        {
            return;
        }

        report(limit);
        end_process();
    }
}    // namespace hpx::detail
