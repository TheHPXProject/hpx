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
#include <utility>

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
            // relaxed: busy_ orders the work of the threads that do it, and
            // a thread that skips it reads nothing it wrote
            if (version == done_version_.load(std::memory_order_relaxed))
            {
                return;
            }

            // acquire: sees what the thread that was at it before has
            // written (the release is in leave)
            if (busy_.exchange(true, std::memory_order_acquire))
            {
                return;
            }
            leave const on_exit{busy_};

            if (HPX_FORWARD(F, f)())
            {
                done_version_.store(version, std::memory_order_relaxed);
            }
        }

    private:
        // Lets the next thread in, whatever way the scope is left.
        struct leave
        {
            std::atomic<bool>& busy;
            ~leave()
            {
                busy.store(false, std::memory_order_release);
            }
        };

        // Not a mutex: f may call code that suspends the HPX thread, which
        // may go on on another OS thread, or that comes back here. A flag
        // has no owner, so any thread may clear it, and one that finds it
        // set leaves.
        std::atomic<bool> busy_{false};
        std::atomic<std::uint64_t> done_version_{0};
    };
}    // namespace hpx::parcelset::policies::mailbox

#endif
