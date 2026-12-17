//  Copyright (c) 2019 Thomas Heller
//  Copyright (c) 2022-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/execution_base/agent_base.hpp>
#include <hpx/execution_base/agent_ref.hpp>
#include <hpx/execution_base/sender.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/timing.hpp>
#include <hpx/modules/type_support.hpp>

#ifdef HPX_HAVE_SPINLOCK_DEADLOCK_DETECTION
#include <hpx/execution_base/detail/spinlock_deadlock_detection.hpp>
#endif

#include <cstddef>
#include <cstdint>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#endif

namespace hpx::execution_base {

    namespace detail {

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT agent_base& get_default_agent();
    }

    ///////////////////////////////////////////////////////////////////////////
    namespace this_thread {

        namespace detail {

            HPX_CXX_CORE_EXPORT struct agent_storage;
            HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT agent_storage*
            get_agent_storage();
        }    // namespace detail

        HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT reset_agent
        {
            explicit reset_agent(agent_base& impl);
            reset_agent(detail::agent_storage*, agent_base& impl);

            reset_agent(reset_agent const&) = delete;
            reset_agent(reset_agent&&) = delete;
            reset_agent& operator=(reset_agent const&) = delete;
            reset_agent& operator=(reset_agent&&) = delete;

            ~reset_agent();

            detail::agent_storage* storage_;
            agent_base* old_;
        };

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT hpx::execution_base::agent_ref
        agent();

        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void yield(
            char const* desc = "hpx::execution_base::this_thread::yield");
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool yield_k(std::size_t k,
            char const* desc = "hpx::execution_base::this_thread::yield_k");
        HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void suspend(
            char const* desc = "hpx::execution_base::this_thread::suspend");

        HPX_CXX_CORE_EXPORT template <typename Rep, typename Period>
        void sleep_for(std::chrono::duration<Rep, Period> const& sleep_duration,
            char const* desc = "hpx::execution_base::this_thread::sleep_for")
        {
            agent().sleep_for(
                sleep_duration, hpx::move_only_function<bool()>{}, desc);
        }

        HPX_CXX_CORE_EXPORT template <class Clock, class Duration>
        void sleep_until(
            std::chrono::time_point<Clock, Duration> const& sleep_time,
            char const* desc = "hpx::execution_base::this_thread::sleep_until")
        {
            agent().sleep_until(
                sleep_time, hpx::move_only_function<bool()>{}, desc);
        }
    }    // namespace this_thread
}    // namespace hpx::execution_base

#include <hpx/execution_base/stdexec_forward.hpp>
namespace hpx::this_thread::experimental {

    HPX_CXX_CORE_EXPORT using std::this_thread::get_id;
    HPX_CXX_CORE_EXPORT using std::this_thread::sleep_for;
    HPX_CXX_CORE_EXPORT using std::this_thread::sleep_until;
    HPX_CXX_CORE_EXPORT using std::this_thread::yield;

    HPX_CXX_CORE_EXPORT using stdexec::execute_may_block_caller;
    HPX_CXX_CORE_EXPORT using stdexec::execute_may_block_caller_t;

    // this_thread::sync_wait is loaded in the sync_wait.hpp file.
}    // namespace hpx::this_thread::experimental

namespace hpx::util {

    namespace detail {

        // The deadlock detection of the waits for locks (yield_while<Yield>,
        // yield_while_lock): with the spinlock deadlock detection enabled, a
        // wait that takes more rounds than its limit throws
        // hpx::error::deadlock. The waits for an event (yield_while(predicate,
        // name), yield_while_count) don't use it: they may wait far longer
        // than any lock is held, for the runtime to start or the threads of a
        // pool to end, without a deadlock.
        HPX_CXX_CORE_EXPORT inline void check_lock_wait(
            [[maybe_unused]] std::size_t k,
            [[maybe_unused]] char const* thread_name)
        {
#ifdef HPX_HAVE_SPINLOCK_DEADLOCK_DETECTION
            if (k > 32 && get_spinlock_break_on_deadlock_enabled() &&
                k > get_spinlock_deadlock_detection_limit())
            {
                HPX_THROW_EXCEPTION(hpx::error::deadlock, thread_name,
                    "possible deadlock detected");
            }
#endif
        }

        // the yield of the waits for locks, with their deadlock detection
        HPX_CXX_CORE_EXPORT inline bool yield_k(
            std::size_t k, char const* thread_name)
        {
            check_lock_wait(k, thread_name);
            return hpx::execution_base::this_thread::yield_k(k, thread_name);
        }
    }    // namespace detail

    // yield_while<Yield> never suspends the calling thread: with Yield it
    // spins and then yields, without it only spins. It is for the waits of
    // locks, which may be held together with other locks, and of the timer
    // code itself (yield_while_lock below waits for a lock and may suspend).
    // yield_while(predicate, name, true) below also suspends the calling
    // thread for a short time after a few rounds of yielding (see
    // detail::yield_while_suspending).
    HPX_CXX_CORE_EXPORT template <bool Yield, typename Predicate>
    void yield_while(Predicate&& predicate, char const* thread_name = nullptr)
    {
        for (std::size_t k = 0; predicate(); ++k)
        {
            if constexpr (Yield)
            {
                detail::yield_k(k, thread_name);
            }
            else
            {
                detail::yield_k(k % 16, thread_name);
            }
        }
    }

    namespace detail {

        // The number of rounds yield_while yields before it suspends for a
        // short time, and the time it suspends for each round after that.
        inline constexpr std::size_t yield_while_suspend_after = 64;
        inline constexpr std::chrono::microseconds yield_while_suspend_time{
            100};

        // An HPX thread that only yields goes back into its queue right away
        // (execution_agent::yield_k never suspends): a thread with a lower
        // priority on the same core doesn't run meanwhile, and the predicate
        // may wait for just that thread. After a few rounds this suspends the
        // calling thread for a short time instead (an OS thread sleeps). As
        // with an aborted yield, an aborted suspension throws yield_aborted.
        // A wait for a lock (LockWait) has the deadlock detection of the
        // waits for locks in every round, the suspended ones included; a wait
        // for an event has none (see detail::check_lock_wait).
        HPX_CXX_CORE_EXPORT template <bool LockWait, typename Predicate>
        void yield_while_suspending(
            Predicate&& predicate, char const* thread_name)
        {
            for (std::size_t k = 0; predicate(); ++k)
            {
                if constexpr (LockWait)
                {
                    check_lock_wait(k, thread_name);
                }

                if (k < yield_while_suspend_after)
                {
                    hpx::execution_base::this_thread::yield_k(k, thread_name);
                }
                else
                {
                    // an aborted suspension ends the wait as an aborted
                    // yield does (execution_agent::do_yield)
                    char const* const desc =
                        thread_name ? thread_name : "hpx::util::yield_while";
                    if (hpx::execution_base::this_thread::agent().sleep_for(
                            yield_while_suspend_time,
                            hpx::move_only_function<bool()>{},
                            desc) == hpx::threads::thread_restart_state::abort)
                    {
                        HPX_THROW_EXCEPTION(hpx::error::yield_aborted, desc,
                            "the waiting thread was aborted while suspended");
                    }
                }
            }
        }
    }    // namespace detail

    // With allow_timed_suspension the calling thread suspends for a short
    // time after a few rounds of yielding (see detail::yield_while_suspending),
    // otherwise it only spins (yield_while<false>).
    HPX_CXX_CORE_EXPORT template <typename Predicate>
    void yield_while(Predicate&& predicate, char const* thread_name = nullptr,
        bool allow_timed_suspension = true)
    {
        if (allow_timed_suspension)
        {
            detail::yield_while_suspending<false>(
                HPX_FORWARD(Predicate, predicate), thread_name);
        }
        else
        {
            yield_while<false>(HPX_FORWARD(Predicate, predicate), thread_name);
        }
    }

    // yield_while_lock waits for a lock as yield_while(predicate, name) waits
    // for an event: it suspends the calling thread for a short time after a
    // few rounds of yielding (see detail::yield_while_suspending). Unlike the
    // wait for an event it has the deadlock detection of the waits for locks
    // (see detail::check_lock_wait). It is for locks that may be held for
    // long, such as the mutexes of the processing units of a thread pool.
    HPX_CXX_CORE_EXPORT template <typename Predicate>
    void yield_while_lock(
        Predicate&& predicate, char const* thread_name = nullptr)
    {
        detail::yield_while_suspending<true>(
            HPX_FORWARD(Predicate, predicate), thread_name);
    }

    namespace detail {

        // yield_while_count yields until the predicate returns true
        // required_count times consecutively. This function is used in cases
        // where there is a small false positive rate and repeatedly calling the
        // predicate reduces the rate of false positives overall.
        //
        // Note: This is mostly a hack used to work around the raciness of
        // termination detection for thread pools and the runtime and can be
        // replaced if and when a better solution appears.
        HPX_CXX_CORE_EXPORT template <typename Predicate>
        void yield_while_count(Predicate&& predicate,
            std::size_t required_count, char const* thread_name = nullptr,
            bool allow_timed_suspension = true)
        {
            std::size_t count = 0;
            for (std::size_t k = 0; /**/; ++k)
            {
                if (!predicate())
                {
                    if (++count > required_count)
                    {
                        return;
                    }
                }
                else
                {
                    count = 0;
                    hpx::execution_base::this_thread::yield_k(
                        allow_timed_suspension ? k : k % 16, thread_name);
                }
            }
        }

        // yield_while_count_timeout is similar to yield_while_count, with the
        // addition of a timeout parameter. If the timeout is exceeded, waiting
        // is stopped and the function returns false. If the predicate is
        // successfully waited for the function returns true.
        HPX_CXX_CORE_EXPORT template <typename Predicate>
        bool yield_while_count_timeout(Predicate&& predicate,
            std::size_t required_count,
            hpx::chrono::steady_duration const& rel_time,
            char const* thread_name = nullptr,
            bool allow_timed_suspension = true)
        {
            // Initialize timer only if needed
            bool const use_timeout =
                rel_time.value() != std::chrono::steady_clock::duration(0);

            auto const abs_time = rel_time.from_now();

            std::size_t count = 0;
            for (std::size_t k = 0; /**/; ++k)
            {
                if (use_timeout &&
                    abs_time <= std::chrono::steady_clock().now())
                {
                    return false;
                }

                if (!predicate())
                {
                    if (++count > required_count)
                    {
                        return true;
                    }
                }
                else
                {
                    count = 0;
                    hpx::execution_base::this_thread::yield_k(
                        allow_timed_suspension ? k : k % 16, thread_name);
                }
            }
        }

        // yield_while_count_timeout is similar to yield_while_count, with the
        // addition of a timeout parameter and a stop_token. If the timeout is
        // exceeded or stop is requested, waiting is stopped and the function
        // returns false. If the predicate is successfully waited for the
        // function returns true.
        HPX_CXX_CORE_EXPORT template <typename Predicate, typename StopToken>
        bool yield_while_count_timeout(Predicate&& predicate,
            StopToken&& stop_token, std::size_t required_count,
            hpx::chrono::steady_duration const& rel_time,
            char const* thread_name = nullptr,
            bool allow_timed_suspension = true)
        {
            // Initialize timer only if needed
            bool const use_timeout =
                rel_time.value() != std::chrono::steady_clock::duration(0);

            auto const abs_time = rel_time.from_now();

            std::size_t count = 0;
            for (std::size_t k = 0; /**/; ++k)
            {
                if (stop_token.stop_requested())
                {
                    return false;
                }

                if (use_timeout && abs_time <= hpx::chrono::steady_clock::now())
                {
                    return false;
                }

                if (!predicate())
                {
                    if (++count > required_count)
                    {
                        return true;
                    }
                }
                else
                {
                    count = 0;
                    hpx::execution_base::this_thread::yield_k(
                        allow_timed_suspension ? k : k % 16, thread_name);
                }
            }
        }
    }    // namespace detail
}    // namespace hpx::util
