//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::detail {

    /// The exit code of a process that was ended because its locality hasn't
    /// started within hpx.startup_timeout.
    HPX_CXX_EXPORT inline constexpr int startup_timeout_exit_code = 70;

    /// Ends the process if its locality hasn't started within a given time.
    ///
    /// A locality that connects to a running application needs the others,
    /// mostly locality 0, until it runs. If those are gone it may wait forever,
    /// and nothing else ends it: supervision starts only once it runs.
    ///
    /// The time is watched by an OS thread of its own. There are no HPX
    /// threads yet while the locality registers, and later those may be what
    /// waits forever.
    HPX_CXX_EXPORT class startup_limit
    {
    public:
        /// Starts to watch the time, unless \a limit isn't positive.
        HPX_EXPORT explicit startup_limit(std::chrono::milliseconds limit);

        /// Stops watching. If the start has failed, the time is watched until
        /// here: the shutdown that follows may wait for the others as well.
        HPX_EXPORT ~startup_limit();

        startup_limit(startup_limit const&) = delete;
        startup_limit(startup_limit&&) = delete;
        startup_limit& operator=(startup_limit const&) = delete;
        startup_limit& operator=(startup_limit&&) = delete;

        /// The locality has started. Doesn't return if the time has passed
        /// just before: the process ends then, so a locality is never ended
        /// once it runs. (Whoever has launched it may have been told right
        /// before that it has connected.)
        HPX_EXPORT void started() noexcept;

    private:
        void watch(std::chrono::milliseconds limit);

        // Not HPX's own primitives: this has to work without the runtime. The
        // mutex is held while the process is ended, see started().
        std::mutex mtx_;
        std::condition_variable cond_;
        bool started_ = false;
        std::thread thread_;
    };

    /// Lets a class have the limit before and after its other base classes: as
    /// the first base class. (The names in startup_limit itself would clash
    /// with those of the other base classes.)
    HPX_CXX_EXPORT struct startup_limit_base
    {
        explicit startup_limit_base(std::chrono::milliseconds const limit)
          : startup_limit_(limit)
        {
        }

        startup_limit startup_limit_;
    };
}    // namespace hpx::detail

#include <hpx/config/warnings_suffix.hpp>
