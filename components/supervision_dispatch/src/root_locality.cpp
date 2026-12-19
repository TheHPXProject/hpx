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

#include <atomic>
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

    // Set once the failure of the root locality was reported: the handler is
    // called at most once in the lifetime of the process. Locality 0 does not
    // come back, and a second report (for instance from a probe of a later
    // join epoch) would only call the handler again while it is still
    // running.
    std::atomic<bool> root_locality_failure_reported{false};

    // Whether this locality leaves normally, i.e. whether its supervision is
    // being finalized, or its runtime is shutting down (hpx::finalize() of
    // the whole application, initiated by locality 0, or hpx::disconnect()
    // of this locality). It doesn't need locality 0 anymore then: a failure
    // of locality 0 is no reason to end the process, its shutdown ends it
    // anyway.
    bool leaving_normally()
    {
        return !hpx::supervision::is_initialized() || !hpx::is_running();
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
    // there is none. An exception that escapes the application's handler, or
    // keeps it from being run (copying it may throw), ends the process like
    // the default handler does: the handler was meant to react to the
    // failure, and nothing else will.
    void run_root_locality_failed_handler(
        hpx::supervision::lifecycle_state const& state)
    {
        hpx::detail::try_catch_exception_ptr(
            [&]() {
                hpx::supervision::root_locality_failed_handler_type f;
                {
                    std::scoped_lock<std::mutex> l(handler_mutex());
                    f = handler();
                }

                if (!f)
                {
                    hpx::supervision::default_root_locality_failed_handler(
                        state);
                }

                f(state);
            },
            [&](std::exception_ptr const& e) {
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

        // A locality that leaves normally doesn't need locality 0 anymore,
        // see leaving_normally().
        if (leaving_normally())
        {
            return;
        }

        // Report it only once, see root_locality_failure_reported. Relaxed:
        // the exchange only decides which caller reports, it publishes
        // nothing (the state is passed on by value).
        if (root_locality_failure_reported.exchange(
                true, std::memory_order_relaxed))
        {
            return;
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
        // one would end the process) must not interfere with it: check again
        // right before running it. Once the handler runs, it owns the
        // process, a shutdown started meanwhile doesn't stop it.
        hpx::detail::try_catch_exception_ptr(
            [&]() {
                hpx::post([state]() {
                    if (!leaving_normally())
                    {
                        run_root_locality_failed_handler(state);
                    }
                });
            },
            [&](std::exception_ptr const&) {
                // The same check as in the posted task above: this locality
                // may have started to leave normally after the check further
                // up, and a thread that can't be created anymore makes that
                // likely.
                if (!leaving_normally())
                {
                    run_root_locality_failed_handler(state);
                }
            });
    }
}    // namespace hpx::supervision
