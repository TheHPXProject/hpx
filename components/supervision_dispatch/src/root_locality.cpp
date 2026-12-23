//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The reaction of a locality to supervision finding the root locality
// (locality 0) failed, see hpx/supervision_dispatch/root_locality.hpp.

#include <hpx/config.hpp>
#include <hpx/modules/async_local.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/supervision.hpp>

#include <hpx/supervision_dispatch/dispatch_api.hpp>
#include <hpx/supervision_dispatch/root_locality.hpp>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <mutex>
#include <string>
#include <utility>

namespace {

    // The handler set by the application. A std::mutex rather than an HPX
    // spinlock guards it, as set_root_locality_failed_handler() may also be
    // called before the runtime is started, i.e. not on an HPX thread. It is
    // never held while the handler runs.
    std::mutex& handler_mutex()
    {
        static std::mutex mtx;
        return mtx;
    }

    // Function-local static, so that it is constructed before its first use,
    // also if that is a call to set_root_locality_failed_handler() from a
    // static initializer of the application.
    hpx::supervision::root_locality_failed_handler_type& handler()
    {
        static hpx::supervision::root_locality_failed_handler_type f;
        return f;
    }

    // Where the notification of the failure of the root locality stands.
    // Guarded by handler_mutex(), together with the decision whether a
    // notification may still start (see begin_notification()).
    enum class notification_state
    {
        // Nothing was reported, or the reported failure was dropped before
        // its handler started: the next failure found is reported.
        idle,

        // A failure was reported and its handler is about to be started (on
        // a thread of its own). finalize() of supervision drops it (back to
        // idle) if it gets there first.
        pending,

        // The handler (or the default one) has started. It is called at most
        // once in the lifetime of the process: locality 0 does not come back,
        // and a second report (for instance from a probe of a later join
        // epoch) would only call the handler again while it is still
        // running. Never left.
        started
    };

    notification_state root_failure_notification = notification_state::idle;

    // Tells the pending notification from earlier ones that were dropped:
    // incremented for every notification that becomes pending, the task
    // that starts it carries the value it got. A task whose notification was
    // dropped (and a later one became pending meanwhile) must not start the
    // later one: that one has a task of its own. Guarded by
    // handler_mutex().
    std::uint64_t root_failure_notification_id = 0;

    // Whether this locality leaves normally, i.e. whether its supervision is
    // being finalized, or its runtime is shutting down (hpx::finalize() of
    // the whole application, initiated by locality 0, or hpx::disconnect()
    // of this locality). It doesn't need locality 0 anymore then: a failure
    // of locality 0 is no reason to end the process, its shutdown ends it
    // anyway. Called with handler_mutex() held, which finalize() of
    // supervision holds as well while it starts (see
    // hpx::supervision::detail::begin_finalize()): either finalize() starts
    // first, and this is seen here, or the decision made here under the lock
    // is seen by finalize().
    bool leaving_normally()
    {
        return !hpx::supervision::is_initialized() || !hpx::is_running();
    }

    // Starts the notification with the given id if it is still pending and
    // this locality doesn't leave normally, and returns the handler to call
    // (an empty one for the default handler). This is the single point at
    // which the handler starts: once the state is started here, the handler
    // owns the process, and a shutdown begun afterwards doesn't stop it. If
    // this locality leaves normally, the notification is dropped instead
    // (back to idle), so that a failure found after supervision was
    // initialized again is reported. Returns false if the handler must not
    // be called.
    bool begin_notification(std::uint64_t const id,
        hpx::supervision::root_locality_failed_handler_type& f)
    {
        std::scoped_lock<std::mutex> l(handler_mutex());

        // Dropped by finalize() (and maybe a new one pending, with a task of
        // its own), or started already.
        if (root_failure_notification != notification_state::pending ||
            root_failure_notification_id != id)
        {
            return false;
        }

        if (leaving_normally())
        {
            root_failure_notification = notification_state::idle;
            return false;
        }

        // Mark it started before copying the handler: if copying throws,
        // the default handler runs (see run_root_locality_failed_handler()).
        root_failure_notification = notification_state::started;
        f = handler();
        return true;
    }

    // Reports that the application's handler couldn't be run, or ended with
    // an exception. Nothing may keep the default handler from running after
    // this, so errors writing the report are dropped: the default handler
    // reports why the process ends in any case.
    void report_handler_exception(std::exception_ptr const& e) noexcept
    {
        hpx::detail::try_catch_exception_ptr(
            [&]() {
                std::string const what = hpx::get_error_what(e);
                LRT_(fatal).format(
                    "hpx::supervision: the handler for the failure of the "
                    "root locality couldn't be run, or ended with an "
                    "exception: {}",
                    what);
                std::cerr << "hpx::supervision: the handler for the failure "
                             "of the root locality couldn't be run, or ended "
                             "with an exception: "
                          << what << "\n";
            },
            [](std::exception_ptr const&) {
                // see above, the default handler runs next
            });
    }

    // Runs f, and drops any exception it throws. The default handler uses
    // it for each of its writes to the standard streams: a stream that throws
    // (the application may have enabled exceptions for it, see
    // std::ios::exceptions()) must neither keep the process from ending nor
    // keep the other streams from being flushed.
    template <typename F>
    void ignore_exceptions(F&& f) noexcept
    {
        hpx::detail::try_catch_exception_ptr(
            HPX_FORWARD(F, f), [](std::exception_ptr const&) {
                // nothing to do, see above
            });
    }

    // Runs the handler set by the application, or the default handler if
    // there is none, if the notification with the given id is still pending
    // (see begin_notification()). An exception that escapes the application's
    // handler, or keeps it from being run (copying it may throw), ends the
    // process like the default handler does: the handler was meant to react
    // to the failure, and nothing else will.
    void run_root_locality_failed_handler(
        std::uint64_t const id, hpx::supervision::lifecycle_state const& state)
    {
        hpx::detail::try_catch_exception_ptr(
            [&]() {
                hpx::supervision::root_locality_failed_handler_type f;
                if (!begin_notification(id, f))
                {
                    return;
                }

                if (!f)
                {
                    hpx::supervision::default_root_locality_failed_handler(
                        state);
                }

                f(state);
            },
            [&](std::exception_ptr const& e) {
                // Thrown by the handler, or by copying it once the
                // notification was started (see begin_notification()). Only
                // locking the mutex could throw before that (it doesn't in
                // practice); ending the process is the safe reaction then as
                // well.
                report_handler_exception(e);
                hpx::supervision::default_root_locality_failed_handler(state);
            });
    }
}    // namespace

namespace hpx::supervision {

    root_locality_failed_handler_type set_root_locality_failed_handler(
        root_locality_failed_handler_type f)
    {
        std::scoped_lock<std::mutex> l(handler_mutex());
        std::swap(handler(), f);
        return f;
    }

    void default_root_locality_failed_handler(lifecycle_state const& state)
    {
        // Nothing below may keep the process from ending: writing to the
        // streams throws if the application enabled exceptions for them
        // (std::ios::exceptions()), and formatting may throw as well.
        bool reported = false;
        ignore_exceptions([&]() {
            // Tell why the process ends. The HPX log may be sent to the
            // console, which is locality 0, so write to std::cerr as well.
            std::uint32_t const here = hpx::get_locality_id();
            LRT_(fatal).format(
                "hpx::supervision: locality {} found the root locality "
                "(locality 0) to have failed (epoch {}), ending the "
                "process with exit code {}",
                here, state.epoch, root_locality_failed_exit_code);

            std::cerr << hpx::util::format(
                "hpx::supervision: locality {} found the root locality "
                "(locality 0) to have failed (epoch {}), ending the "
                "process with exit code {}\n",
                here, state.epoch, root_locality_failed_exit_code);
            reported = true;
        });

        if (!reported)
        {
            // Tell why the process ends at least without the details, through
            // C's stdio, which doesn't throw.
            std::fputs("hpx::supervision: the root locality (locality 0) was "
                       "found to have failed, ending the process\n",
                stderr);
        }

        // Neither std::quick_exit() nor std::_Exit() flush the standard
        // streams, so do it here, so that nothing the application wrote is
        // lost. Each stream on its own: one that throws (e.g. std::cerr,
        // which the diagnostic above may have found broken) must not keep the
        // others from being flushed. The C++ streams may have buffers of
        // their own (std::ios::sync_with_stdio(false), or a different stream
        // buffer), which std::fflush() below doesn't reach. The log messages
        // queued for the console (locality 0) can't be sent anymore, flushing
        // them (hpx::components::cleanup_logging()) would wait for
        // locality 0.
        ignore_exceptions([]() { std::cout.flush(); });
        ignore_exceptions([]() { std::clog.flush(); });
        ignore_exceptions([]() { std::cerr.flush(); });
        std::fflush(nullptr);

        // Don't shut down the runtime, nor destroy static objects, as both
        // may wait for locality 0 (or for threads that do). std::quick_exit()
        // calls the functions registered with std::at_quick_exit(), for
        // applications that want to do something last.
#if defined(HPX_HAVE_CXX11_STD_QUICK_EXIT)
        std::quick_exit(root_locality_failed_exit_code);
#else
        std::_Exit(root_locality_failed_exit_code);
#endif
    }

    void detail::on_peer_fenced(
        hpx::id_type const& peer_locality, std::uint64_t const epoch)
    {
        // Only the root locality (locality 0, where AGAS lives) is of
        // interest here; every other peer is just fenced.
        if (!hpx::naming::is_locality(peer_locality) ||
            hpx::naming::get_locality_id_from_id(peer_locality) != 0)
        {
            return;
        }

        // Locality 0 does nothing: if it found itself unresponsive (a
        // registry may have joined its own locality), it is still there.
        if (hpx::get_locality_id() == 0)
        {
            return;
        }

        // Reserve the notification: report the failure only if none is
        // pending or started (see notification_state), and only if this
        // locality doesn't leave normally (see leaving_normally()), both
        // decided under the lock that finalize() of supervision holds while
        // it starts.
        std::uint64_t id = 0;
        {
            std::scoped_lock<std::mutex> l(handler_mutex());
            if (root_failure_notification != notification_state::idle ||
                leaving_normally())
            {
                return;
            }
            root_failure_notification = notification_state::pending;
            id = ++root_failure_notification_id;
        }

        // The state just recorded for locality 0 on this locality. If it
        // can't be read (it is a local read, so this shouldn't happen), make
        // up the one that was recorded.
        hpx::error_code ec(hpx::throwmode::lightweight);
        lifecycle_state state =
            hpx::supervision::query_state(peer_locality, ec);
        if (ec || state.last_event != event::failed || state.epoch != epoch)
        {
            state = lifecycle_state{};
            state.actor = peer_locality;
            state.last_event = event::failed;
            state.timestamp = std::chrono::steady_clock::now();
            state.epoch = epoch;
        }

        // The caller is a failure detection probe, which has to finish, and
        // the handler may run for a long time (or not return at all), so run
        // it on an HPX thread of its own. If no thread can be created
        // anymore, run it here: it has to run in any case.
        //
        // This locality may start to leave normally before that thread runs.
        // Its shutdown then owns the process, and the handler (the default
        // one would end the process) must not interfere with it:
        // begin_notification() decides that right before the handler is
        // called, under the same lock as finalize() of supervision, and drops
        // the notification then, so that a failure found once supervision is
        // initialized again is reported. Once the handler has started, it
        // owns the process, a shutdown started meanwhile doesn't stop it.
        hpx::detail::try_catch_exception_ptr(
            [&]() {
                hpx::post([id, state]() {
                    run_root_locality_failed_handler(id, state);
                });
            },
            [&](std::exception_ptr const&) {
                run_root_locality_failed_handler(id, state);
            });
    }

    bool detail::begin_finalize(hpx::function_ref<bool()> start_finalize)
    {
        std::scoped_lock<std::mutex> l(handler_mutex());

        // start_finalize() makes is_initialized() return false. Done under
        // the lock, so that a notification is either started before (and
        // owns the process), or sees supervision leave and isn't started.
        if (!start_finalize())
        {
            return false;
        }

        // Drop a notification that is pending still: its task won't start
        // it anymore (see begin_notification()), and a failure found once
        // supervision is initialized again has to be reported.
        if (root_failure_notification == notification_state::pending)
        {
            root_failure_notification = notification_state::idle;
        }
        return true;
    }
}    // namespace hpx::supervision
