//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/threading_base.hpp>

namespace hpx::lcos::local::detail {

    // Takes the lock without reporting an interruption, for places that must
    // not throw one: the lock has to be owned afterwards, or the thread is in
    // a destructor. Taking a lock may yield or suspend the thread, where it
    // can be interrupted. The interruption is requested again once the lock
    // was taken, the thread sees it at its next interruption point.
    HPX_CXX_CORE_EXPORT template <typename Lock>
    void lock_uninterrupted(Lock& l)
    {
        bool interrupted = false;
        auto const try_lock = [&] {
            try
            {
                l.lock();
                return true;
            }
            catch (hpx::thread_interrupted const&)
            {
                interrupted = true;
            }
            catch (hpx::exception const& e)
            {
                // interrupting a thread sets the request first and resumes the
                // thread afterwards, which may reach the next attempt
                if (!interrupted || e.get_error() != hpx::error::yield_aborted)
                {
                    throw;
                }
            }
            return false;
        };

        // The lock is tried again only after the handlers were left, a thread
        // must not be suspended inside of them.
        while (!try_lock())
        {
        }

        if (interrupted)
        {
            threads::get_self_id_data()->interrupt();
        }
    }

    // Releases the lock for the duration of a wait. The caller of the wait
    // expects to own the lock again afterwards.
    HPX_CXX_CORE_EXPORT template <typename Lock>
    class relocking_guard
    {
    public:
        explicit relocking_guard(Lock& l)
          : l_(l)
        {
            l_.unlock();
        }

        relocking_guard(relocking_guard const&) = delete;
        relocking_guard(relocking_guard&&) = delete;
        relocking_guard& operator=(relocking_guard const&) = delete;
        relocking_guard& operator=(relocking_guard&&) = delete;

        ~relocking_guard()
        {
            lock_uninterrupted(l_);
        }

    private:
        Lock& l_;
    };
}    // namespace hpx::lcos::local::detail
