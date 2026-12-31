//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// The reaction of a locality to supervision finding the root locality
// (locality 0) failed, see hpx/supervision_dispatch/root_locality.hpp.

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/format.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/supervision.hpp>

#include <hpx/supervision_dispatch/dispatch_api.hpp>
#include <hpx/supervision_dispatch/root_locality.hpp>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <mutex>
#include <optional>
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

    // Finalizing supervision invalidates every notification queued during
    // that cycle. Only a handler that actually started owns the process.
    // Both fields are protected by handler_mutex().
    std::uint64_t supervision_cycle = 0;
    bool root_failure_started = false;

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

}    // namespace

namespace hpx::supervision {

    void detail::root_failure_notification::operator()() const
    {
        // Reading supervision state can suspend the HPX thread. Do it
        // before taking the OS mutex used to claim handler delivery.
        hpx::error_code ec(hpx::throwmode::lightweight);
        auto const state = hpx::supervision::query_state(
            hpx::naming::get_id_from_locality_id(0), ec);
        if (ec || state.ec || state.last_event != event::failed ||
            state.epoch != epoch)
            return;
#if defined(HPX_HAVE_FORCE_DISCONNECT) && defined(HPX_HAVE_NETWORKING)
        if (incarnation &&
            hpx::parcelset::detail::locality_epoch_incarnation(0) !=
                *incarnation)
            return;
#endif

        std::unique_lock<std::mutex> l(handler_mutex());
        if (root_failure_started || supervision_cycle != cycle ||
            leaving_normally())
            return;
        root_failure_started = true;

        hpx::detail::try_catch_exception_ptr(
            [&]() {
                auto f = handler();
                l.unlock();
                if (!f)
                {
                    hpx::supervision::default_root_locality_failed_handler(
                        state);
                }

                f(state);
            },
            [&](std::exception_ptr const& e) {
                // Copying the handler may have thrown before unlocking.
                if (l.owns_lock())
                    l.unlock();
                // If the application cannot handle root loss, the default
                // handler must end the process, also when the copy throws.
                report_handler_exception(e);
                hpx::supervision::default_root_locality_failed_handler(state);
            });
    }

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

    std::optional<detail::root_failure_notification>
    detail::make_root_failure_notification(hpx::id_type const& peer_locality,
        std::uint64_t const epoch, std::optional<std::uint64_t> incarnation)
    {
        // Locality 0 may have found itself unresponsive, but is still here.
        if (!hpx::naming::is_locality(peer_locality) ||
            hpx::naming::get_locality_id_from_id(peer_locality) != 0 ||
            hpx::get_locality_id() == 0)
            return std::nullopt;

        std::scoped_lock<std::mutex> l(handler_mutex());
        if (root_failure_started || leaving_normally())
            return std::nullopt;
        return root_failure_notification{supervision_cycle, epoch, incarnation};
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

        ++supervision_cycle;
        return true;
    }
}    // namespace hpx::supervision
