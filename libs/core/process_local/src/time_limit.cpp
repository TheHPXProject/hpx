//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/process_local/process_group.hpp>
#include <hpx/process_local/time_limit.hpp>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>

namespace hpx::process {

    time_limit::time_limit(process_group const& group,
        std::chrono::steady_clock::duration limit,
        std::chrono::steady_clock::duration grace)
    {
        // more than ten years is none in practice, and longer waits could
        // overflow the clock's time points (and end at once)
        limit = (std::min) (limit,
            std::chrono::steady_clock::duration(
                std::chrono::hours(24 * 365 * 10)));
        thread_ = std::thread(
            [this, &group, limit, grace] { watch(group, limit, grace); });
    }

    time_limit::~time_limit()
    {
        finish();
    }

    void time_limit::watch(process_group const& group,
        std::chrono::steady_clock::duration limit,
        std::chrono::steady_clock::duration grace)
    {
        {
            std::unique_lock<std::mutex> lock(mtx_);
            if (cv_.wait_for(lock, limit, [this] { return done_; }))
                return;
            expired_ = true;
        }
        group.terminate();

        // The grace period ends early once nothing of the group runs, or
        // the child has exited (finish): what is left of the group then are
        // processes that closed the child's output, which the kill below
        // ends at once.
        constexpr auto poll = std::chrono::milliseconds(100);
        for (std::chrono::steady_clock::duration waited{};
            waited < grace && group.running(); waited += poll)
        {
            std::unique_lock<std::mutex> lock(mtx_);
            if (cv_.wait_for(lock, poll, [this] { return done_; }))
                break;
        }
        if (group.running())
            group.kill();

        grace_over_ = true;
    }

    bool time_limit::expired() const noexcept
    {
        return expired_;
    }

    bool time_limit::grace_over() const noexcept
    {
        return grace_over_;
    }

    bool time_limit::finish()
    {
        {
            std::lock_guard<std::mutex> lock(mtx_);
            done_ = true;
        }
        cv_.notify_one();
        if (thread_.joinable())
            thread_.join();
        return expired_;
    }
}    // namespace hpx::process
