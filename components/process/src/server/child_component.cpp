//  Copyright (c) 2016-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/modules/async_combinators.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/futures.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/synchronization.hpp>

#include <hpx/components/process/child.hpp>
#include <hpx/components/process/server/child.hpp>

#include <hpx/modules/process_local.hpp>

#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <utility>

#if !defined(HPX_WINDOWS)
#include <cerrno>
#include <thread>

#include <sys/types.h>
#include <sys/wait.h>
#endif
#include <vector>

///////////////////////////////////////////////////////////////////////////////
HPX_REGISTER_ACTION(hpx::components::process::server::child::terminate_action,
    hpx_components_process_server_child_terminate_action)

HPX_REGISTER_ACTION(
    hpx::components::process::server::child::wait_for_exit_action,
    hpx_components_process_server_child_wait_for_exit)

HPX_REGISTER_ACTION(hpx::components::process::server::child::locality_action,
    hpx_components_process_server_child_locality_action)

namespace hpx::components::process::server {

    hpx::shared_future<void> child::all_forwarded(
        std::vector<hpx::future<void>>&& forwardings)
    {
        return hpx::when_all(HPX_MOVE(forwardings))
            .then(hpx::launch::sync,
                [](hpx::future<std::vector<hpx::future<void>>> all) {
                    std::vector<hpx::future<void>> ended = all.get();
                    for (auto& forwarding : ended)
                    {
                        // the first error is reported
                        if (forwarding.has_exception())
                            forwarding.get();
                    }
                })
            .share();
    }

    void child::terminate()
    {
        // a child whose exit was collected is gone (on POSIX systems its pid
        // may already be another process's); the exit is collected under
        // the same lock, so it can't be collected between the check and the
        // signal
        std::lock_guard<hpx::spinlock> l(reap_mtx_);
        if (!exited_.load(std::memory_order_relaxed))
            hpx::process::terminate(process_);
    }

    int child::collect_exit()
    {
#if !defined(HPX_WINDOWS)
        // Waits for the child's end without collecting it: until it is
        // collected (below, under the lock terminate takes) its pid can't
        // be reused, and collecting an ended child doesn't block.
        siginfo_t info{};
        int ret;
        do
        {
            ret = ::waitid(P_PID, static_cast<id_t>(process_.pid), &info,
                WEXITED | WNOWAIT);
        } while (ret == -1 && errno == EINTR);
        if (ret != -1)
        {
            std::lock_guard<hpx::spinlock> l(reap_mtx_);
            int const code = hpx::process::wait_for_exit(process_);
            exited_.store(true, std::memory_order_relaxed);
            return code;
        }
        // The wait failed: the child is polled for instead, each time under
        // the lock, so that it is still collected under it, and terminate
        // can signal it in between.
        while (true)
        {
            {
                std::lock_guard<hpx::spinlock> l(reap_mtx_);
                int status = 0;
                pid_t const pid = ::waitpid(process_.pid, &status, WNOHANG);
                if (pid == -1 && errno != EINTR)
                {
                    // it can't be collected here: its pid isn't signaled
                    // any more either
                    int const error = errno;
                    exited_.store(true, std::memory_order_relaxed);
                    HPX_THROW_EXCEPTION(hpx::error::invalid_status,
                        "process::server::child::collect_exit",
                        "waitpid(2) failed with error {}", error);
                }
                // as hpx::process::wait_for_exit: a child ended by a signal
                // exits with 128 + the signal's number
                if (pid == process_.pid && WIFEXITED(status))
                {
                    exited_.store(true, std::memory_order_relaxed);
                    return WEXITSTATUS(status);
                }
                if (pid == process_.pid && WIFSIGNALED(status))
                {
                    exited_.store(true, std::memory_order_relaxed);
                    return 128 + WTERMSIG(status);
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
#else
        // on Windows the child's handle keeps its id from being reused
        // until the handle is closed, so no lock is needed
        int const code = hpx::process::wait_for_exit(process_);
        exited_.store(true, std::memory_order_relaxed);
        return code;
#endif
    }

    int child::wait_for_exit()
    {
        // the child's exit can be collected only once (on POSIX systems a
        // second waitpid fails): the first call waits for it, the others
        // share its result
        hpx::shared_future<int> exit_code;
        {
            std::lock_guard<hpx::mutex> l(exit_mtx_);
            if (!exit_code_.valid())
            {
                exit_code_ = hpx::run_as_os_thread([this]() {
                    return collect_exit();
                }).share();
            }
            exit_code = exit_code_;
        }

        // all of the child's redirected output has been written once its
        // forwardings have ended (at the end of their pipes); that is
        // waited for also if the exit couldn't be collected
        exit_code.wait();
        forwarded_.wait();
        int const code = exit_code.get();
        forwarded_.get();
        return code;
    }

    hpx::future<hpx::id_type> child::locality() const
    {
        // A future of its own for every caller, which the action hands back
        // once it is ready (a remote caller gets the id then).
        return locality_.then(
            hpx::launch::sync, [](hpx::shared_future<hpx::id_type> const& id) {
                return id.get();    // rethrows if the child ended first
            });
    }

    void child::set_locality(hpx::shared_future<hpx::id_type> locality)
    {
        locality_ = HPX_MOVE(locality);
    }

    std::optional<int> child::try_get_exit_code()
    {
        constexpr int unknown = -1;

        std::lock_guard<hpx::mutex> l(exit_mtx_);
        if (exit_code_.valid())
        {
            if (!exit_code_.is_ready())
                return std::nullopt;
            return exit_code_.has_exception() ? unknown : exit_code_.get();
        }

        std::lock_guard<hpx::spinlock> rl(reap_mtx_);
        hpx::error_code ec(hpx::throwmode::lightweight);
        std::optional<int> const code = hpx::process::wait_for_exit_for(
            process_, std::chrono::milliseconds(0), ec);
        if (ec)
            return unknown;    // wait_for_exit reports the error

        if (code)
        {
            exited_.store(true, std::memory_order_relaxed);
            exit_code_ = hpx::make_ready_future(*code).share();
        }
        return code;
    }
}    // namespace hpx::components::process::server
