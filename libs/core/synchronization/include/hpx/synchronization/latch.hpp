//  Copyright (c) 2015-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/synchronization/latch.hpp
/// \page hpx::latch
/// \headerfile hpx/latch.hpp

#pragma once

#include <hpx/assert.hpp>
#include <hpx/contracts.hpp>
#include <hpx/modules/concurrency.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/synchronization/detail/condition_variable.hpp>
#include <hpx/synchronization/spinlock.hpp>

#include <hpx/config.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <atomic>
#include <limits>
#include <mutex>
#include <utility>
#endif

///////////////////////////////////////////////////////////////////////////////
namespace hpx {

    /// Latches are a thread coordination mechanism that allow one or more
    /// threads to block until an operation is completed. An individual latch is
    /// a single-use object; once the operation has been completed, the latch
    /// cannot be reused.
    HPX_CXX_CORE_EXPORT class latch
    {
    public:
        latch(latch const&) = delete;
        latch(latch&&) = delete;
        latch& operator=(latch const&) = delete;
        latch& operator=(latch&&) = delete;

    protected:
        /// Mutex type used to protect the latch's waiters.
        using mutex_type = hpx::spinlock;

    public:
        /// Initialize the latch
        ///
        /// Requires: count >= 0.
        /// Synchronization: None
        /// Postconditions: counter_ == count.
        ///
        explicit latch(std::ptrdiff_t const count) HPX_PRE(count >= 0)
          : counter_(count)
          , notified_(count == 0)
        {
            HPX_CONTRACT_ASSERT(count >= 0);
        }

        /// Requires: No threads are blocked at the synchronization point.
        ///
        /// \note May be called even if some threads have not yet returned
        ///       from wait() or count_down_and_wait(), provided that counter_
        ///       is 0.
        /// \note The destructor might not return until all threads have exited
        ///       wait() or count_down_and_wait().
        /// \note It is the caller's responsibility to ensure that no other
        ///       thread enters wait() after one thread has called the
        ///       destructor. This may require additional coordination.
#if defined(HPX_DEBUG)
        ~latch()
        {
            HPX_ASSERT(counter_ == 0);
        }
#else
        ~latch() = default;
#endif

        /// Returns:        The maximum value of counter that the implementation
        ///                 supports.
        static constexpr std::ptrdiff_t(max)() noexcept
        {
            return (std::numeric_limits<std::ptrdiff_t>::max)();
        }

        /// Decrements counter_ by n. Does not block.
        ///
        /// Requires: counter_ >= n and n >= 0.
        ///
        /// Synchronization: Synchronizes with all calls that block on this
        /// latch and with all try_wait calls on this latch that return true .
        ///
        /// \throws Nothing.
        ///
        void count_down(std::ptrdiff_t const update) HPX_PRE(update >= 0)
        {
            HPX_CONTRACT_ASSERT(update >= 0);

            std::unique_lock<mutex_type> l(mtx_.data_);

            std::ptrdiff_t const old_count =
                counter_.fetch_sub(update, std::memory_order_acq_rel);

            if (old_count == update)
            {
                notified_ = true;
                notify_waiters(HPX_MOVE(l));
            }
            else
            {
                // The handler may re-enter the latch.
                l.unlock();
                HPX_CONTRACT_ASSERT(old_count >= update);
            }
        }

        /// Returns:        With very low probability false (for example,
        ///                 briefly while count_down() is completing
        ///                 notification after counter_ reaches 0). Otherwise,
        ///                 counter == 0. Callers should not treat a false
        ///                 return value as guaranteeing that not all threads
        ///                 have arrived.
        bool try_wait() const noexcept
        {
            if (counter_.load(std::memory_order_acquire) != 0)
            {
                return false;
            }
            std::unique_lock l(mtx_.data_, std::try_to_lock);
            return l.owns_lock() && notified_;
        }

        /// If counter_ is 0, returns immediately. Otherwise, blocks the
        /// calling thread at the synchronization point until counter_
        /// reaches 0.
        ///
        /// \throws Nothing.
        ///
        void wait() const
        {
            // 26110: Caller failing to hold lock 'this->mtx_.data_'
            // 26117: Releasing unheld lock 'this->mtx_.data_'
#if defined(HPX_MSVC)
#pragma warning(push)
#pragma warning(disable : 26110 26117)
#endif

            std::unique_lock l(mtx_.data_);

            wait_locked(l);

            HPX_ASSERT_LOCKED(l, counter_.load(std::memory_order_relaxed) == 0);
            HPX_ASSERT_LOCKED(l, notified_);

#if defined(HPX_MSVC)
#pragma warning(pop)
#endif
        }

        /// Effects: Equivalent to:
        ///             count_down(update);
        ///             wait();
        ///
        /// Requires: counter_ >= update and update >= 0.
        void arrive_and_wait(std::ptrdiff_t update = 1) HPX_PRE(update >= 0)
        {
            HPX_CONTRACT_ASSERT(update >= 0);

            std::unique_lock l(mtx_.data_);

            std::ptrdiff_t const old_count =
                counter_.fetch_sub(update, std::memory_order_acq_rel);

            // 26110: Caller failing to hold lock 'this->mtx_.data_'
            // 26111: Caller failing to release lock 'this->mtx_.data_'
            // 26115: Failing to release lock 'this->mtx_.data_'
            // 26117: Releasing unheld lock 'this->mtx_.data_'
#if defined(HPX_MSVC)
#pragma warning(push)
#pragma warning(disable : 26110 26111 26115 26117)
#endif
            if (old_count > update)
            {
                wait_locked(l);

                HPX_ASSERT_LOCKED(
                    l, counter_.load(std::memory_order_relaxed) == 0);
                HPX_ASSERT_LOCKED(l, notified_);
            }
            else
            {
                notified_ = true;
                notify_waiters(HPX_MOVE(l));
            }

            // Violations (old_count < update) take the else branch and release
            // the lock before calling the handler. Only locals are safe here:
            // notifying waiters may destroy the latch.
            HPX_CONTRACT_ASSERT(old_count >= update);
        }

    private:
        void wait_locked(std::unique_lock<mutex_type>& l) const
        {
            while (counter_.load(std::memory_order_acquire) > 0 || !notified_)
            {
                cond_.data_.wait(l, "hpx::latch::wait");
            }
        }

    protected:
        /// Wakes the waiting threads after the latch reaches zero.
        void notify_waiters(std::unique_lock<mutex_type>&& l) const
        {
            // Note: we use notify_one repeatedly instead of notify_all as we
            // know that our implementation of condition_variable::notify_one
            // relinquishes the lock before resuming the waiting thread
            // that avoids suspension of this thread when it tries to
            // re-lock the mutex while exiting from condition_variable::wait
            while (cond_.data_.notify_one(
                HPX_MOVE(l), threads::thread_priority::boost))
            {
                l = std::unique_lock(mtx_.data_);
            }
        }

        /// Mutex protecting the wait condition.
        mutable util::cache_line_data<mutex_type> mtx_;
        /// Condition variable used by waiting threads.
        mutable util::cache_line_data<
            hpx::lcos::local::detail::condition_variable>
            cond_;
        /// Number of arrivals still required.
        std::atomic<std::ptrdiff_t> counter_;
        /// Whether the notification state permits waiting threads to proceed.
        bool notified_;
    };
}    // namespace hpx

namespace hpx::lcos::local {

    ///////////////////////////////////////////////////////////////////////////
    /// A latch maintains an internal counter_ that is initialized when the
    /// latch is created. Threads may block at a synchronization point waiting
    /// for counter_ to be decremented to 0. When counter_ reaches 0, all such
    /// blocked threads are released.
    ///
    /// Calls to countdown_and_wait() , count_down() , wait() , is_ready(),
    /// count_up() , and reset() behave as atomic operations.
    ///
    /// \note   A \a hpx::latch is not an LCO in the sense that it has no global
    /// id, and it can't be triggered using the action (parcel) mechanism. Use
    /// hpx::distributed::latch instead if this is required. It is just a low
    /// level synchronization primitive allowing to synchronize a given number
    /// of \a threads.
    HPX_CXX_CORE_EXPORT class latch : public hpx::latch
    {
    public:
        latch(latch const&) = delete;
        latch(latch&&) = delete;
        latch& operator=(latch const&) = delete;
        latch& operator=(latch&&) = delete;

    public:
        /// Initialize the latch
        ///
        /// Requires: count >= 0.
        /// Synchronization: None
        /// Postconditions: counter_ == count.
        ///
        explicit latch(std::ptrdiff_t const count)
          : hpx::latch(count)
        {
        }

        /// Requires: No threads are blocked at the synchronization point.
        ///
        /// \note May be called even if some threads have not yet returned
        ///       from wait() or count_down_and_wait(), provided that counter_
        ///       is 0.
        /// \note The destructor might not return until all threads have exited
        ///       wait() or count_down_and_wait().
        /// \note It is the caller's responsibility to ensure that no other
        ///       thread enters wait() after one thread has called the
        ///       destructor. This may require additional coordination.
        ~latch() = default;

        /// Decrements counter_ by 1 . Blocks at the synchronization point
        /// until counter_ reaches 0.
        ///
        /// Requires: counter_ > 0.
        ///
        /// Synchronization: Synchronizes with all calls that block on this
        /// latch and with all is_ready calls on this latch that return true.
        ///
        /// \throws Nothing.
        ///
        void count_down_and_wait()
        {
            hpx::latch::arrive_and_wait();
        }

        /// Returns:        true if counter_ == 0 and count_down() has set
        ///                 notified_ and released the internal mutex; may
        ///                 spuriously return false for a moment after
        ///                 counter_ reaches 0 while count_down() is updating
        ///                 the latch state. Callers should not treat false as
        ///                 guaranteeing that not all threads have arrived.
        ///                 Does not block.
        ///
        /// \throws Nothing.
        ///
        bool is_ready() const noexcept
        {
            return hpx::latch::try_wait();
        }

        /// Aborts all threads waiting on the latch.
        void abort_all() const
        {
            // 26115: Failing to release lock 'this->mtx_.data_'
#if defined(HPX_MSVC)
#pragma warning(push)
#pragma warning(disable : 26115)
#endif

            std::unique_lock l(mtx_.data_);
            cond_.data_.abort_all(HPX_MOVE(l));

#if defined(HPX_MSVC)
#pragma warning(pop)
#endif
        }

        /// Increments counter_ by n. Does not block.
        ///
        /// Requires:  n >= 0.
        ///
        /// \throws Nothing.
        ///
        void count_up(std::ptrdiff_t const n)
        {
            HPX_ASSERT(n >= 0);

            std::ptrdiff_t const old_count =
                counter_.fetch_add(n, std::memory_order_acq_rel);

            HPX_ASSERT(old_count > 0);
            HPX_UNUSED(old_count);
        }

        /// Reset counter_ to n. Does not block.
        ///
        /// Requires:  n >= 0.
        ///
        /// \throws Nothing.
        void reset(std::ptrdiff_t const n)
        {
            HPX_ASSERT(n >= 0);

            std::unique_lock<mutex_type> l(mtx_.data_);
            counter_.store(n, std::memory_order_release);
            notified_ = (n == 0);

            if (notified_)
            {
                notify_waiters(HPX_MOVE(l));
            }
        }

        /// Effects: Equivalent to:
        ///             if (is_ready())
        ///                 reset(count);
        ///             count_up(n);
        /// Returns: true if the latch was reset
        bool reset_if_needed_and_count_up(
            std::ptrdiff_t const n, std::ptrdiff_t const count)
        {
            HPX_ASSERT(n >= 0);
            HPX_ASSERT(count >= 0);

            std::unique_lock l(mtx_.data_);

            if (notified_)
            {
                notified_ = false;

                std::ptrdiff_t const old_count =
                    counter_.fetch_add(n + count, std::memory_order_relaxed);

                HPX_ASSERT(old_count == 0);
                HPX_UNUSED(old_count);

                return true;
            }

            std::ptrdiff_t const old_count =
                counter_.fetch_add(n, std::memory_order_relaxed);

            HPX_ASSERT(old_count > 0);
            HPX_UNUSED(old_count);

            return false;
        }
    };
}    // namespace hpx::lcos::local
