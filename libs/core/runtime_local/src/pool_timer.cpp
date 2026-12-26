//  Copyright (c) 2016 Bibek Wagle
//  Copyright (c) 2024-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/assert.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/execution_base.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/io_service.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/synchronization.hpp>
#include <hpx/modules/thread_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/runtime_local/pool_timer.hpp>
#include <hpx/runtime_local/runtime_local.hpp>
#include <hpx/runtime_local/shutdown_function.hpp>

#include <asio/basic_waitable_timer.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace hpx::util::detail {

    namespace {

        // Whether it is too late during shutdown to register the termination
        // of a timer (see register_pre_shutdown_function() and
        // register_shutdown_function()).
        bool too_late_to_register_termination(bool const pre_shutdown)
        {
            runtime const* rt = get_runtime_ptr();
            return rt != nullptr &&
                rt->get_state() > (pre_shutdown ? hpx::state::pre_shutdown :
                                                  hpx::state::shutdown);
        }

        // Whether the registration of a timer's termination failed because
        // it came too late: the registration throws an hpx::exception with
        // invalid_status then. hpx::get_error() is not enough, it maps the
        // code of a std::system_error to an hpx::error as well.
        bool is_late_registration_error(std::exception_ptr const& e)
        {
            try
            {
                std::rethrow_exception(e);
            }
            catch (hpx::exception const& he)
            {
                return he.get_error() == hpx::error::invalid_status;
            }
            catch (...)
            {
                return false;
            }
        }

        // Identifies the thread that runs a callback of a timer: the HPX
        // thread if there is one (it may move to another OS thread while it
        // is suspended), the OS thread otherwise.
        struct callback_caller
        {
            callback_caller()
            {
                if (threads::get_self_ptr() != nullptr)
                {
                    hpx_id = threads::get_self_id();
                }
                else
                {
                    os_id = std::this_thread::get_id();
                }
            }

            friend bool operator==(
                callback_caller const& lhs, callback_caller const& rhs) noexcept
            {
                return lhs.hpx_id == rhs.hpx_id && lhs.os_id == rhs.os_id;
            }

            threads::thread_id_type hpx_id;
            std::thread::id os_id;
        };
    }    // namespace

    ///////////////////////////////////////////////////////////////////////////
    class pool_timer : public std::enable_shared_from_this<pool_timer>
    {
        friend class util::pool_timer;

        using mutex_type = hpx::spinlock;

    public:
        pool_timer();

        pool_timer(hpx::function<bool()> const& f,
            hpx::function<void()> const& on_term, std::string description,
            bool pre_shutdown);

        pool_timer(pool_timer const&) = delete;
        pool_timer(pool_timer&&) = delete;
        pool_timer& operator=(pool_timer const&) = delete;
        pool_timer& operator=(pool_timer&&) = delete;

        ~pool_timer();

        bool start(
            hpx::chrono::steady_duration const& time_duration, bool evaluate);
        bool stop();

        [[nodiscard]] bool is_started() const
        {
            std::lock_guard<mutex_type> l(mtx_);
            return is_started_;
        }
        [[nodiscard]] bool is_terminated() const
        {
            std::lock_guard<mutex_type> l(mtx_);
            return is_terminated_;
        }
        void timer_handler(std::uint64_t generation, std::error_code const&);

        void terminate();    // handle system shutdown
        bool stop_locked();

        // Terminate the timer and wait for the callbacks that are still
        // running on other threads, for the owner that is about to go away
        void terminate_and_wait();

    private:
        using deadline_timer =
            ::asio::basic_waitable_timer<std::chrono::steady_clock>;

        mutable mutex_type mtx_;
        hpx::function<bool()> f_;          ///< function to call
        hpx::function<void()> on_term_;    ///< function to call on termination
        std::string description_;    ///< description of this interval timer

        bool pre_shutdown_ =
            false;    ///< execute termination during pre-shutdown
        bool is_started_ = false;    ///< timer has been started (is running)
        bool first_start_ =
            true;    ///< flag to distinguish first start invocation
        bool is_terminated_ = false;    ///< The timer has been terminated
        bool is_stopped_ = false;
        std::uint64_t generation_ = 0;
        deadline_timer* timer_ = nullptr;

        // The threads that run f_ or on_term_ right now. Both are called
        // without holding mtx_, so the owner of the callbacks must not go
        // away while they run (see terminate_and_wait).
        std::vector<callback_caller> running_callbacks_;

        void begin_callback_locked()
        {
            running_callbacks_.emplace_back();
        }

        // Locks mtx_ for the code that can't let an exception escape (the
        // end of a callback, run by a scope_exit, and the destructor's
        // wait): the deadlock detection of the spinlocks, if enabled, throws
        // from a lock that waits too long, and the lock is tried again then.
        void lock_retrying() const
        {
            for (bool locked = false; !locked;)
            {
                try
                {
                    mtx_.lock();
                    locked = true;
                }
                catch (...)
                {
                    locked = false;
                }
            }
        }

        void end_callback()
        {
            lock_retrying();
            std::lock_guard<mutex_type> l(mtx_, std::adopt_lock);
            callback_caller const self;
            for (auto it = running_callbacks_.begin();
                it != running_callbacks_.end(); ++it)
            {
                if (*it == self)
                {
                    running_callbacks_.erase(it);
                    return;
                }
            }
            HPX_ASSERT(false);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    pool_timer::pool_timer()
      : timer_(new deadline_timer(
            hpx::get_runtime().get_thread_pool("timer_pool")->get_io_service()))
    {
    }

    pool_timer::pool_timer(hpx::function<bool()> const& f,
        hpx::function<void()> const& on_term, std::string description,
        bool pre_shutdown)
      : f_(f)
      , on_term_(on_term)
      , description_(HPX_MOVE(description))
      , pre_shutdown_(pre_shutdown)
      , timer_(new deadline_timer(
            hpx::get_runtime().get_thread_pool("timer_pool")->get_io_service()))
    {
    }

    void pool_timer::timer_handler(
        std::uint64_t generation, std::error_code const& err)
    {
        bool call_callback = false;
        {
            std::lock_guard<mutex_type> l(mtx_);
            if (generation != generation_ || is_stopped_ || is_terminated_)
                return;

            is_started_ = false;
            call_callback = !err;
            if (call_callback)
            {
                begin_callback_locked();
            }
        }

        if (call_callback)
        {
            auto const on_exit =
                hpx::experimental::scope_exit([this] { end_callback(); });
            [[maybe_unused]] auto _ = f_();
        }
    }

    bool pool_timer::start(
        hpx::chrono::steady_duration const& time_duration, bool /* evaluate_ */)
    {
        std::unique_lock<mutex_type> l(mtx_);
        if (is_terminated_ || timer_ == nullptr)
            return false;

        if (!is_started_)
        {
            // A timer whose termination can't be registered anymore isn't
            // started: nothing would stop it during shutdown.
            if (first_start_ && too_late_to_register_termination(pre_shutdown_))
            {
                return false;
            }

            std::uint64_t const generation = ++generation_;
            is_stopped_ = false;
            is_started_ = true;

            if (first_start_)
            {
                first_start_ = false;

                std::exception_ptr registration_failed;
                {
                    hpx::unlock_guard<std::unique_lock<mutex_type>> ul(l);
                    hpx::detail::try_catch_exception_ptr(
                        [&]() {
                            if (pre_shutdown_)
                            {
                                register_pre_shutdown_function(
                                    util::deferred_call(&pool_timer::terminate,
                                        this->shared_from_this()));
                            }
                            else
                            {
                                register_shutdown_function(
                                    util::deferred_call(&pool_timer::terminate,
                                        this->shared_from_this()));
                            }
                        },
                        [&](std::exception_ptr e) {
                            registration_failed = HPX_MOVE(e);
                        });
                }

                if (registration_failed)
                {
                    // Nothing registered the termination: a start that came
                    // in while the lock was released skipped it, and so
                    // would every later one, so the next start tries again.
                    // The start is undone unless a newer one owns the timer
                    // now (a timer left marked as started would never start
                    // again).
                    first_start_ = true;
                    if (generation == generation_)
                    {
                        is_started_ = false;
                    }

                    // shutdown went past the point of registering the
                    // termination since the check above; anything else, like
                    // running out of memory, goes to the caller
                    if (is_late_registration_error(registration_failed) &&
                        too_late_to_register_termination(pre_shutdown_))
                    {
                        LRT_(debug).format("pool_timer::start: {}",
                            hpx::get_error_what(registration_failed));
                        return false;
                    }

                    l.unlock();
                    std::rethrow_exception(registration_failed);
                }
            }

            if (generation != generation_ || is_terminated_ ||
                timer_ == nullptr)
                return false;

            HPX_ASSERT(timer_ != nullptr);

            // Posting the wait allocates and may throw: the timer isn't
            // started then (the lock is held, no other start came in).
            hpx::detail::try_catch_exception_ptr(
                [&]() {
                    timer_->expires_at(time_duration.from_now());
                    timer_->async_wait(hpx::bind_front(    //-V779
                        &pool_timer::timer_handler, this->shared_from_this(),
                        generation));
                },
                [&](std::exception_ptr const& e) {
                    is_started_ = false;
                    std::rethrow_exception(e);
                });

            return true;
        }
        return false;
    }

    bool pool_timer::stop()
    {
        std::lock_guard<mutex_type> l(mtx_);
        return stop_locked();
    }

    bool pool_timer::stop_locked()
    {
        if (!is_terminated_ && is_started_ && !is_stopped_)
        {
            is_started_ = false;
            is_stopped_ = true;
            ++generation_;

            HPX_ASSERT(timer_ != nullptr);
            timer_->cancel();
            return true;
        }
        return false;
    }

    void pool_timer::terminate()
    {
        deadline_timer* timer = nullptr;
        {
            std::lock_guard<mutex_type> l(mtx_);
            if (is_terminated_)
                return;

            is_terminated_ = true;
            ++generation_;
            if (is_started_ && !is_stopped_)
            {
                is_started_ = false;
                is_stopped_ = true;
                HPX_ASSERT(timer_ != nullptr);
                timer_->cancel();
            }

            timer = timer_;
            timer_ = nullptr;

            if (on_term_)
            {
                begin_callback_locked();
            }
        }

        std::unique_ptr<deadline_timer> timer_guard(timer);
        if (on_term_)
        {
            auto const on_exit =
                hpx::experimental::scope_exit([this] { end_callback(); });
            on_term_();
        }
    }

    void pool_timer::terminate_and_wait()
    {
        terminate();

        // Another thread may have called terminate (the timer's shutdown
        // function) or timer_handler just before, and may still run, or be
        // about to run, the owner's callback. Wait for it, unless that
        // callback is the one destroying the owner.
        callback_caller const self;
        auto const callback_runs_elsewhere = [&] {
            lock_retrying();
            std::lock_guard<mutex_type> l(mtx_, std::adopt_lock);
            for (auto const& caller : running_callbacks_)
            {
                if (!(caller == self))
                {
                    return true;
                }
            }
            return false;
        };

        // The callback may run on an HPX thread of lower priority on this
        // core: suspend for short times instead of only yielding.
        char const* const desc = "pool_timer::terminate_and_wait";
        bool done = false;
        try
        {
            hpx::util::yield_while(callback_runs_elsewhere, desc);
            done = true;
        }
        catch (...)
        {
            done = false;
        }

        // A destructor can't let an exception escape: after an aborted
        // suspension, or the deadlock detection of the spinlocks (if
        // enabled; with a limit below yield_while's rounds of yielding it
        // throws before yield_while suspends), keep waiting without that
        // detection, yielding and then suspending for short times as
        // yield_while does, until the callback is done.
        for (std::size_t k = 0; !done; ++k)
        {
            try
            {
                if (!callback_runs_elsewhere())
                {
                    done = true;
                }
                else if (k < hpx::util::detail::yield_while_suspend_after)
                {
                    hpx::execution_base::this_thread::yield_k(k, desc);
                }
                else
                {
                    hpx::execution_base::this_thread::agent().sleep_for(
                        hpx::util::detail::yield_while_suspend_time,
                        hpx::move_only_function<bool()>{}, desc);
                }
            }
            catch (...)
            {
                done = false;
            }
        }
    }

    pool_timer::~pool_timer()
    {
        try
        {
            terminate();
        }
        // NOLINTNEXTLINE(bugprone-empty-catch)
        catch (...)
        {
        }
    }
}    // namespace hpx::util::detail

namespace hpx::util {

    pool_timer::pool_timer() = default;

    pool_timer::pool_timer(hpx::function<bool()> const& f,
        hpx::function<void()> const& on_term, std::string const& description,
        bool pre_shutdown)
      : timer_(std::make_shared<detail::pool_timer>(
            f, on_term, description, pre_shutdown))
    {
    }

    bool pool_timer::init(hpx::function<bool()> const& f,
        hpx::function<void()> const& on_term, std::string const& description,
        bool pre_shutdown)
    {
        if (timer_ == nullptr)
        {
            timer_ = std::make_shared<detail::pool_timer>(
                f, on_term, description, pre_shutdown);
            return true;
        }
        return false;
    }

    pool_timer::~pool_timer()
    {
        // The callbacks refer to the owner of this timer, which goes away
        // next: don't leave one running.
        if (timer_ != nullptr)
            timer_->terminate_and_wait();
    }

    bool pool_timer::start(
        hpx::chrono::steady_duration const& time_duration, bool evaluate) const
    {
        if (timer_ != nullptr)
            return timer_->start(time_duration, evaluate);
        return false;
    }

    bool pool_timer::stop() const
    {
        if (timer_ != nullptr)
            return timer_->stop();
        return false;
    }

    bool pool_timer::is_started() const
    {
        if (timer_ != nullptr)
            return timer_->is_started();
        return false;
    }

    bool pool_timer::is_terminated() const
    {
        if (timer_ != nullptr)
            return timer_->is_terminated();
        return false;
    }

    bool pool_timer::is_valid() const
    {
        return timer_ != nullptr;
    }
}    // namespace hpx::util
