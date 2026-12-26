//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <atomic>
#include <cstdint>
#include <mutex>

namespace hpx::parcelset::policies::mailbox {

    // Does work that depends on states which count their changes in a
    // version (see membership::version) only when the version has changed
    // since the work last finished, one thread at a time, and costs a load
    // otherwise. Called by whoever progresses the transport, often: a
    // thread that finds another one at the work leaves without waiting.
    class version_gate
    {
    public:
        // Runs f() unless version is the one recorded last, or another
        // thread is running an f. f returns whether it has finished with
        // the states as of version: it is not run for version again then.
        // An f that returns false (e.g. a peer that still leaves) is run
        // again next time, though the version is the same. version is read
        // before f looks at the states: a change while f looks changes the
        // version again, and f is run for it next time (recording version
        // after f, as here, or before it is the same then).
        template <typename F>
        void run(std::uint64_t const version, F&& f)
        {
            // relaxed: the mutex orders the work of the threads that do
            // it, and a thread that skips it reads nothing it wrote
            if (version == done_version_.load(std::memory_order_relaxed))
            {
                return;
            }

            std::unique_lock l(mtx_, std::try_to_lock);
            if (!l.owns_lock())
            {
                return;
            }

            if (f())
            {
                done_version_.store(version, std::memory_order_relaxed);
            }
        }

    private:
        std::mutex mtx_;
        std::atomic<std::uint64_t> done_version_{0};
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
