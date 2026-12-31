//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file hpx/supervision_dispatch/root_locality.hpp
/// \page hpx::supervision::root_locality_failed_exit_code
/// \page hpx::supervision::root_locality_failed_handler_type
/// \page hpx::supervision::set_root_locality_failed_handler
/// \page hpx::supervision::default_root_locality_failed_handler
/// \headerfile hpx/supervision_dispatch.hpp

// What a locality does once supervision finds that the root locality
// (locality 0) has failed. Without locality 0, and AGAS there, no other
// locality can do anything useful anymore: nothing in the runtime tells it
// that locality 0 is gone, and its shutdown (hpx::finalize(),
// hpx::disconnect()) would only wait for locality 0. Only supervision has the
// heartbeats and time limits to notice it, so it reacts: it calls the handler
// the application registered here, or, without one, ends the process.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/supervision.hpp>

#include <hpx/supervision_dispatch/export_definitions.hpp>

#include <cstdint>
#include <optional>

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::supervision {

    /// \brief The exit code of a process that the default handler ended
    ///        because supervision found the root locality (locality 0) to
    ///        have failed.
    ///
    /// 69 is \c EX_UNAVAILABLE of the BSD \c sysexits.h ("a service is
    /// unavailable"): the service lost is locality 0, with AGAS there. It is
    /// distinct from the codes an HPX application ends with otherwise (0, 1
    /// after an error, 134 after \c std::abort()), so that whoever started
    /// the process can tell why it ended.
    inline constexpr int root_locality_failed_exit_code = 69;

    /// \brief The type of the function that is called once supervision finds
    ///        the root locality (locality 0) to have failed, see
    ///        \a set_root_locality_failed_handler().
    ///
    /// The argument is the lifecycle state this locality recorded for the
    /// root locality: \c actor is the id of locality 0,
    /// \c last_event is \c event::failed, and \c epoch is the epoch of
    /// locality 0 that was found to have failed.
    using root_locality_failed_handler_type =
        hpx::function<void(lifecycle_state const&)>;

    /// \brief Set the function that is called once supervision on this
    ///        locality finds the root locality (locality 0) to have failed.
    ///
    /// A locality other than locality 0 that has joined locality 0 under
    /// supervision (\a hpx::supervision::init() with discovery reaching
    /// locality 0, or an explicit \a registry::join()) watches it with its
    /// failure detection, as every other peer: it fences locality 0 once
    /// locality 0's heartbeats stop arriving, or once this locality could not
    /// reach it several times in a row. Fencing locality 0 fails the calls
    /// that still wait for a reply from there with
    /// \a hpx::error::locality_was_disconnected, as for every other peer, and
    /// then calls the handler set here, or, if none is set,
    /// \a default_root_locality_failed_handler(), which ends the process.
    /// These calls are completed on HPX threads of their own (completing them
    /// runs their continuations), so some of them may complete only while the
    /// handler already runs. A handler can wait for them: they don't need
    /// locality 0 anymore. This covers only the calls the runtime tracks as
    /// waiting for locality 0: the future of an \a hpx::async_continue, or of
    /// a call to an object that supports migration made while the caller
    /// didn't know the object's current locality, may still wait forever, a
    /// handler must not wait for these.
    ///
    /// \param f  [in] The new handler. An empty function restores the
    ///           default handler.
    ///
    /// \returns  The handler set before, an empty function if none was set.
    ///
    /// \note The handler is started at most once in the lifetime of the
    ///       process, on an HPX thread of its own (or, if no HPX thread can be
    ///       created anymore, on the thread of failure detection that found
    ///       the failure), with no lock of supervision held. It may use HPX,
    ///       but nothing that needs locality 0 (AGAS, \a hpx::finalize(),
    ///       \a hpx::disconnect(), calls to locality 0), as that would wait
    ///       forever. It is meant to save what the application needs and to
    ///       end the process, for instance by calling
    ///       \a default_root_locality_failed_handler(), or
    ///       \c std::quick_exit() or \c std::_Exit() with a code of its own.
    /// \note If the handler returns, supervision does nothing more: the
    ///       process keeps running, locality 0 stays fenced (and is no longer
    ///       watched), and it is up to the application to end the process.
    ///       An exception that escapes the handler (or keeps it from being
    ///       called) ends the process as the default handler does.
    /// \note The handler may be set at any time, also before the runtime is
    ///       started or before \a hpx::supervision::init() is called: it is
    ///       looked up only when it is about to be called, on the thread that
    ///       calls it, shortly after locality 0 was found to have failed. The
    ///       handler set at that point is called (the default handler if
    ///       none is set then), also if a different one was set when the
    ///       failure was found.
    /// \note It is never called on locality 0 itself, nor if this locality
    ///       leaves supervision (\a hpx::supervision::finalize() has started)
    ///       or its runtime is not running anymore (\a hpx::finalize() or
    ///       \a hpx::disconnect() have started) by the time the handler would
    ///       be called, also if the failure was found before, since a
    ///       locality that leaves normally does not need locality 0 anymore.
    ///       A handler that has started is not stopped by these. Whether
    ///       the handler starts or \a hpx::supervision::finalize() leaves
    ///       first is decided once, under a lock both take: once
    ///       \a hpx::supervision::finalize() has started, no handler starts
    ///       anymore, and a failure found before whose handler didn't start
    ///       is dropped. Once supervision is initialized again, a new failure
    ///       of locality 0 is reported as if none was found before. A failure
    ///       that locality 0 reports for itself (as opposed to one this
    ///       locality found) does not call it either.
    /// \note This function is thread safe.
    HPX_SUPERVISION_DISPATCH_EXPORT root_locality_failed_handler_type
    set_root_locality_failed_handler(root_locality_failed_handler_type f);

    /// \brief The handler that is used if the application has not set one
    ///        with \a set_root_locality_failed_handler(): ends the process.
    ///
    /// Writes a message to \c std::cerr (and to the HPX log), flushes the
    /// standard streams of C and C++ and ends the process with
    /// \c std::quick_exit(root_locality_failed_exit_code) (\c std::_Exit()
    /// where \c std::quick_exit() is not available). It does not shut down the
    /// runtime, as that would only wait for locality 0: neither static
    /// objects are destroyed nor functions registered with \c std::atexit()
    /// or \a hpx::register_shutdown_function() are called, but functions
    /// registered with \c std::at_quick_exit() are (by \c std::quick_exit()
    /// only, the \c std::_Exit() fallback doesn't call them). Log messages
    /// that are still queued to be sent to the console (locality 0) are
    /// lost; those written to files or to the standard streams of this
    /// process are not.
    ///
    /// \param state [in] The lifecycle state recorded for locality 0, as
    ///              passed to a handler (see
    ///              \a root_locality_failed_handler_type).
    ///
    /// \note A handler set with \a set_root_locality_failed_handler() can call
    ///       this function to end the process the default way once it has
    ///       done what it needs to.
    [[noreturn]] HPX_SUPERVISION_DISPATCH_EXPORT void
    default_root_locality_failed_handler(lifecycle_state const& state);

    namespace detail {

        /// \cond NOINTERNAL
        // Capture the supervision cycle when the probe finds a fence. The
        // callable validates the fence again when its HPX thread runs.
        struct root_failure_notification
        {
            std::uint64_t cycle;
            std::uint64_t epoch;
            std::optional<std::uint64_t> incarnation;

            HPX_SUPERVISION_DISPATCH_EXPORT void operator()() const;
        };

        HPX_SUPERVISION_DISPATCH_EXPORT std::optional<root_failure_notification>
        make_root_failure_notification(hpx::id_type const& peer_locality,
            std::uint64_t epoch, std::optional<std::uint64_t> incarnation);

        // Called by hpx::supervision::finalize() to start leaving supervision:
        // runs start_finalize (which moves supervision out of its active
        // state and returns whether it did) under the lock that also decides
        // whether the handler starts. Either the handler has started before
        // (and owns the process), or it isn't started anymore: a failure
        // found before, whose handler hasn't started yet, is dropped, so that
        // a failure found once supervision is initialized again is reported.
        // Returns what start_finalize returned.
        HPX_SUPERVISION_DISPATCH_EXPORT bool begin_finalize(
            hpx::function_ref<bool()> start_finalize);
        /// \endcond
    }    // namespace detail
}    // namespace hpx::supervision

#include <hpx/config/warnings_suffix.hpp>
