//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file finalize.hpp
/// \page hpx::finalize, hpx::disconnect
/// \headerfile hpx/init.hpp

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#if defined(HPX_HAVE_DISTRIBUTED_RUNTIME)
#include <hpx/modules/naming_base.hpp>
#endif
#include <hpx/modules/timing.hpp>

#include <hpx/config/warnings_prefix.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <chrono>
#endif

/// \namespace hpx
namespace hpx {
    /// \brief Main function to gracefully terminate the HPX runtime system.
    ///
    /// The function \a hpx::finalize is the main way to (gracefully) exit any
    /// HPX application. It must be called at least once, but can be called
    /// multiple times as well. However, only the first invocation will have
    /// effect. It will notify all connected localities to finish execution.
    /// Only after all other localities have exited this function will return,
    /// allowing to exit the console locality as well.
    ///
    /// During the execution of this function the runtime system will invoke
    /// all registered shutdown functions (see \a hpx::init) on all localities.
    ///
    /// \param shutdown_timeout This parameter allows to specify a timeout (in
    ///           seconds), specifying how long any of the connected
    ///           localities should wait for pending tasks to be executed.
    ///           After this timeout, all suspended HPX-threads will be aborted.
    ///           Note, that this function will not abort any running
    ///           HPX-threads. In any case the shutdown will not proceed as long
    ///           as there is at least one pending/running HPX-thread.
    ///
    ///           The value (`-1.0`) will try to find a globally set
    ///           timeout value (can be set as the configuration parameter
    ///           `hpx.shutdown_timeout`), and if that is not set or `-1.0` as
    ///           well, it will disable any timeout, each connected
    ///           locality will wait for all existing HPX-threads to terminate.
    ///
    /// \param local_wait This parameter allows to specify a local wait time
    ///           (in microseconds) before the connected localities will be
    ///           notified and the overall shutdown process starts.
    ///
    ///           The value (`-1.0`) will try to find a globally set
    ///           wait time value (can be set as the configuration parameter
    ///           "hpx.finalize_wait_time"), and if this is not set or `-1.0`
    ///           as well, it will disable any addition local wait time before
    ///           proceeding.
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns  This function will always return zero.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     This overload is deprecated, use the overload taking
    ///           hpx::chrono::steady_duration arguments instead.
    ///
    /// This function will not wait for all connected localities to exit,
    /// rather it informs all connected localities that they should exit
    /// whenever there is no more work to be done.
    ///
    /// Using this function is an alternative to \a hpx::disconnect, these
    /// functions do not need to be called both.
    HPX_CXX_EXPORT HPX_DEPRECATED_V(2, 0,
        "hpx::finalize with double timeout arguments is deprecated, use "
        "the overload taking hpx::chrono::steady_duration arguments instead")
        HPX_EXPORT int finalize(double shutdown_timeout, double local_wait,
            hpx::error_code& ec = throws);

    /// \brief Main function to gracefully terminate the HPX runtime system.
    ///
    /// The function \a hpx::finalize is the main way to (gracefully) exit any
    /// HPX application. It must be called at least once, but can be called
    /// multiple times as well. However, only the first invocation will have
    /// effect. It will notify all connected localities to finish execution.
    /// Only after all other localities have exited this function will return,
    /// allowing to exit the console locality as well.
    ///
    /// During the execution of this function the runtime system will invoke
    /// all registered shutdown functions (see \a hpx::init) on all localities.
    ///
    /// \param shutdown_timeout This parameter allows to specify a timeout (in
    ///           seconds), specifying how long any of the connected
    ///           localities should wait for pending tasks to be executed.
    ///           After this timeout, all suspended HPX-threads will be aborted.
    ///           Note, that this function will not abort any running
    ///           HPX-threads. In any case the shutdown will not proceed as long
    ///           as there is at least one pending/running HPX-thread.
    ///
    ///           The value (`-1.0`) will try to find a globally set
    ///           timeout value (can be set as the configuration parameter
    ///           `hpx.shutdown_timeout`), and if that is not set or `-1.0` as
    ///           well, it will disable any timeout, each connected
    ///           locality will wait for all existing HPX-threads to terminate.
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns  This function will always return zero.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     This overload is deprecated, use the overload taking
    ///           hpx::chrono::steady_duration arguments instead.
    ///
    /// This function will not wait for all connected localities to exit,
    /// rather it informs all connected localities that they should exit
    /// whenever there is no more work to be done.
    ///
    /// Using this function is an alternative to \a hpx::disconnect, these
    /// functions do not need to be called both.
    HPX_CXX_EXPORT HPX_DEPRECATED_V(2, 0,
        "hpx::finalize with double timeout arguments is deprecated, use "
        "the overload taking hpx::chrono::steady_duration arguments instead")
        HPX_EXPORT
        int finalize(double shutdown_timeout, hpx::error_code& ec = throws);

    /// \brief Main function to gracefully terminate the HPX runtime system.
    ///
    /// The function \a hpx::finalize is the main way to (gracefully) exit any
    /// HPX application. It must be called at least once, but can be called
    /// multiple times as well. However, only the first invocation will have
    /// effect. It will notify all connected localities to finish execution.
    /// Only after all other localities have exited this function will return,
    /// allowing to exit the console locality as well.
    ///
    /// During the execution of this function the runtime system will invoke
    /// all registered shutdown functions (see \a hpx::init) on all localities.
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns  This function will always return zero.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// This function will not wait for all connected localities to exit,
    /// rather it informs all connected localities that they should exit
    /// whenever there is no more work to be done.
    ///
    /// Using this function is an alternative to \a hpx::disconnect, these
    /// functions do not need to be called both.
    HPX_CXX_EXPORT HPX_EXPORT int finalize(hpx::error_code& ec = throws);

    /// \brief Main function to gracefully terminate the HPX runtime system.
    ///
    /// The function \a hpx::finalize is the main way to (gracefully) exit any
    /// HPX application. It must be called at least once, but can be called
    /// multiple times as well. However, only the first invocation will have
    /// effect. It will notify all connected localities to finish execution.
    /// Only after all other localities have exited this function will return,
    /// allowing to exit the console locality as well.
    ///
    /// During the execution of this function the runtime system will invoke
    /// all registered shutdown functions (see \a hpx::init) on all localities.
    ///
    /// \param shutdown_timeout This parameter allows to specify a timeout,
    ///           specifying how long any of the connected localities should
    ///           wait for pending tasks to be executed. After this timeout,
    ///           all suspended HPX-threads will be aborted. Note, that this
    ///           function will not abort any running HPX-threads. In any case
    ///           the shutdown will not proceed as long as there is at least
    ///           one pending/running HPX-thread.
    ///
    ///           Any std::chrono::duration is implicitly convertible to
    ///           hpx::chrono::steady_duration, e.g.
    ///           `hpx::finalize(std::chrono::seconds(60))`. Pass the timeout
    ///           explicitly to use it; call the overload taking no arguments
    ///           to use the globally configured default (see configuration
    ///           parameter `hpx.shutdown_timeout`).
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns  This function will always return zero.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// This function will not wait for all connected localities to exit,
    /// rather it informs all connected localities that they should exit
    /// whenever there is no more work to be done.
    ///
    /// Using this function is an alternative to \a hpx::disconnect, these
    /// functions do not need to be called both.
    HPX_CXX_EXPORT HPX_EXPORT int finalize(
        hpx::chrono::steady_duration shutdown_timeout,
        hpx::error_code& ec = throws);

    /// \brief Terminate any application non-gracefully.
    ///
    /// The function \a hpx::terminate is the non-graceful way to exit any
    /// application immediately. It can be called from any locality and will
    /// terminate all localities currently used by the application.
    ///
    /// \note    This function will cause HPX to call `std::terminate()` on
    ///          all localities associated with this application. If the function
    ///          is called not from an HPX thread it will fail and return an error
    ///          using the argument \a ec.
    HPX_CXX_EXPORT [[noreturn]] HPX_EXPORT void terminate();

    /// \brief Disconnect this locality from the application.
    ///
    /// The function \a hpx::disconnect can be used to disconnect a locality
    /// from a running HPX application.
    ///
    /// During the execution of this function the runtime system will invoke
    /// all registered shutdown functions (see \a hpx::init) on this locality.
    //
    /// \param shutdown_timeout This parameter allows to specify a timeout (in
    ///           seconds), specifying how long this locality should wait
    ///           for pending tasks to be executed. After this timeout, all
    ///           suspended HPX-threads will be aborted.
    ///           Note, that this function will not abort any running
    ///           HPX-threads. In any case the shutdown will not proceed as long
    ///           as there is at least one pending/running HPX-thread.
    ///
    ///           The value (`-1.0`) will try to find a globally set
    ///           timeout value (can be set as the configuration parameter
    ///           "hpx.shutdown_timeout"), and if that is not set or `-1.0` as
    ///           well, it will disable any timeout, each connected
    ///           locality will wait for all existing HPX-threads to terminate.
    ///
    /// \param localwait This parameter allows to specify a local wait time
    ///           (in microseconds) before the connected localities will be
    ///           notified and the overall shutdown process starts.
    ///
    ///           The value (`-1.0`) will try to find a globally set
    ///           wait time value (can be set as the configuration parameter
    ///           `hpx.finalize_wait_time`), and if this is not set or `-1.0`
    ///           as well, it will disable any addition local wait time before
    ///           proceeding.
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns  This function will always return zero.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     This overload is deprecated, use the overload taking
    ///           hpx::chrono::steady_duration arguments instead.
    ///
    /// This function will not wait for this locality to finish executing,
    /// rather it informs this locality that it should disconnect whenever
    /// there is no more work to be done.
    ///
    HPX_CXX_EXPORT HPX_DEPRECATED_V(2, 0,
        "hpx::disconnect with double timeout arguments is deprecated, use "
        "the overload taking hpx::chrono::steady_duration arguments instead")
        HPX_EXPORT int disconnect(double shutdown_timeout, double localwait,
            hpx::error_code& ec = throws);

    /// \brief Disconnect this locality from the application.
    ///
    /// The function \a hpx::disconnect can be used to disconnect a locality
    /// from a running HPX application.
    ///
    /// During the execution of this function the runtime system will invoke
    /// all registered shutdown functions (see \a hpx::init) on this locality.
    ///
    /// \param shutdown_timeout This parameter allows to specify a timeout (in
    ///           seconds), specifying how long this locality should wait
    ///           for pending tasks to be executed. After this timeout, all
    ///           suspended HPX-threads will be aborted.
    ///           Note, that this function will not abort any running
    ///           HPX-threads. In any case the shutdown will not proceed as long
    ///           as there is at least one pending/running HPX-thread.
    ///
    ///           The value (`-1.0`) will try to find a globally set
    ///           timeout value (can be set as the configuration parameter
    ///           "hpx.shutdown_timeout"), and if that is not set or `-1.0` as
    ///           well, it will disable any timeout, each connected
    ///           locality will wait for all existing HPX-threads to terminate.
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns  This function will always return zero if successful, -1 otherwise.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// This function will not wait for this locality to finish executing,
    /// rather it informs this locality that it should disconnect whenever
    /// there is no more work to be done.
    ///
    /// \note     This overload is deprecated, use the overload taking
    ///           hpx::chrono::steady_duration arguments instead.
    ///
    HPX_CXX_EXPORT HPX_DEPRECATED_V(2, 0,
        "hpx::disconnect with double timeout arguments is deprecated, use "
        "the overload taking hpx::chrono::steady_duration arguments instead")
        HPX_EXPORT
        int disconnect(double shutdown_timeout, hpx::error_code& ec = throws);

    /// \brief Disconnect this locality from the application.
    ///
    /// The function \a hpx::disconnect can be used to disconnect a locality
    /// from a running HPX application.
    ///
    /// During the execution of this function the runtime system will invoke
    /// all registered shutdown functions (see \a hpx::init) on this locality.
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns  This function will always return zero if successful, -1 otherwise.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     Calls to components that have migrated away from this locality
    ///           may still be on their way here. The locality waits for them
    ///           and forwards them before it leaves. It gives up if none of
    ///           them has arrived for 5 seconds, or if another locality doesn't
    ///           respond within that time. Calls that arrive later are lost,
    ///           there is a warning in the log then.
    ///
    /// This function will not wait for this locality to finish executing,
    /// rather it informs this locality that it should disconnect whenever
    /// there is no more work to be done.
    ///
    HPX_CXX_EXPORT HPX_EXPORT int disconnect(hpx::error_code& ec = throws);

    /// \brief Disconnect this locality from the application.
    ///
    /// The function \a hpx::disconnect can be used to disconnect a locality
    /// from a running HPX application.
    ///
    /// During the execution of this function the runtime system will invoke
    /// all registered shutdown functions (see \a hpx::init) on this locality.
    ///
    /// \param shutdown_timeout This parameter allows to specify a timeout,
    ///           specifying how long this locality should wait for pending
    ///           tasks to be executed. After this timeout, all suspended
    ///           HPX-threads will be aborted. Note, that this function will
    ///           not abort any running HPX-threads. In any case the shutdown
    ///           will not proceed as long as there is at least one
    ///           pending/running HPX-thread.
    ///
    ///           Any std::chrono::duration is implicitly convertible to
    ///           hpx::chrono::steady_duration, e.g.
    ///           `hpx::disconnect(std::chrono::seconds(60))`. Pass the timeout
    ///           explicitly to use it; call the overload taking no arguments
    ///           to use the globally configured default (see configuration
    ///           parameter `hpx.shutdown_timeout`).
    ///
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw
    ///           on error instead.
    ///
    /// \returns  This function will always return zero.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// \note     Calls to components that have migrated away from this locality
    ///           may still be on their way here. The locality waits for them
    ///           and forwards them before it leaves. It gives up if none of
    ///           them has arrived for 5 seconds, or if another locality doesn't
    ///           respond within that time. Calls that arrive later are lost,
    ///           there is a warning in the log then.
    ///
    /// This function will not wait for this locality to finish executing,
    /// rather it informs this locality that it should disconnect whenever
    /// there is no more work to be done.
    ///
    HPX_CXX_EXPORT HPX_EXPORT int disconnect(
        hpx::chrono::steady_duration shutdown_timeout,
        hpx::error_code& ec = throws);

#if defined(HPX_HAVE_DISTRIBUTED_RUNTIME)
    /// \brief Force disconnecting the given locality from the application.
    ///
    /// The function \a hpx::force_disconnect can be used to disconnect a
    /// locality from a running HPX application.
    ///
    /// This function can be called on any locality to force the disconnect of
    /// a different (i.e. the given) locality. Only the console locality removes
    /// localities, so when called on another locality it asks the console to
    /// remove the given locality and waits for the result. It cannot be used
    /// by a locality to disconnect itself (use \a hpx::disconnect() without
    /// the locality argument for this purpose), nor to disconnect the console
    /// locality; it fails with \a hpx::error::bad_parameter in both cases.
    ///
    /// Only a locality that connected late can be removed this way. The
    /// function fails with \a hpx::error::bad_parameter if the given locality
    /// started with the application, was already disconnected, or is being
    /// disconnected by another call.
    ///
    /// \param locality The locality to remove from the distributed connection
    ///        caches
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw on
    ///           error instead.
    ///
    /// \returns  This function will always return zero if successful, -1 otherwise.
    ///
    /// \note     As long as \a ec is not pre-initialized to \a hpx::throws this
    ///           function doesn't throw but returns the result code using the
    ///           parameter \a ec. Otherwise, it throws an instance of
    ///           hpx::exception.
    ///
    /// This function blocks until the locality has been removed from AGAS and
    /// the remaining localities have dropped it from their connection caches.
    /// From then on they don't send calls to old addresses of migrated objects
    /// there anymore. It waits a bounded time (a few seconds) for the
    /// locality to acknowledge its shutdown, and for each of the remaining
    /// localities to handle the request, so a locality that can't be
    /// reached (it hangs, died without having been disconnected, or the
    /// network to it is partitioned) does not block the caller indefinitely.
    /// Delivering the request to a remaining locality that wasn't reached in
    /// time is continued in the background, on a best effort basis only: if
    /// connecting to that locality fails in the meantime, the request is
    /// dropped, and it is not sent again once the locality can be reached
    /// again. A remaining locality drops its cached connections to the removed
    /// locality on its own once they fail, whether or not it got the request.
    /// The time limits rely on a worker thread of the caller's thread pool to
    /// be free: the TCP parcelport connects synchronously, so with a single
    /// worker thread (--hpx:threads=1), a connect to a host that doesn't
    /// answer delays the caller until the operating system gives up on it.
    ///
    /// Calls of actions on the removed locality whose results have not arrived
    /// yet (on any of the remaining localities) fail with
    /// \a hpx::error::locality_was_disconnected, possibly shortly after this
    /// function returned. On a remaining locality that couldn't be reached in
    /// time, this happens only if it gets the request later; if it never does,
    /// its calls may wait forever. Results that arrive later are dropped. This
    /// doesn't cover \a hpx::async_continue, nor calls to an object that
    /// supports migration if the caller didn't know the object's current
    /// locality when it made the call: these may still wait forever.
    ///
    /// This function may be called while the runtime system is running, and
    /// from a pre-shutdown function (see
    /// \a hpx::register_pre_shutdown_function). These run between the two
    /// rounds of termination detection of \a hpx::finalize(); the second
    /// round, the shutdown functions and the shutdown of the localities leave
    /// the removed locality out.
    ///
    HPX_CXX_EXPORT HPX_EXPORT int force_disconnect(
        hpx::id_type const& locality, hpx::error_code& ec = throws);

    /// \brief Force disconnecting the given locality from the application.
    ///
    /// Does the same as \a hpx::force_disconnect(hpx::id_type const&,
    /// hpx::error_code&), but waits at most for the given time for the locality
    /// to acknowledge its shutdown.
    ///
    /// \param locality The locality to remove from the distributed connection
    ///        caches
    /// \param shutdown_timeout The time to wait for the locality to run its
    ///        (pre-)shutdown functions. Zero (or less) doesn't wait at all: use
    ///        this if the process of the locality is known to have ended. A
    ///        locality that still runs is asked to shut down in this case as
    ///        well, but it may be removed before the request has reached it.
    /// \param ec [in,out] this represents the error status on exit, if this
    ///           is pre-initialized to \a hpx#throws the function will throw on
    ///           error instead.
    ///
    /// \returns  This function will always return zero if successful, -1 otherwise.
    ///
    /// \note     The time doesn't limit how long the remaining localities take
    ///           to be told, for which the function waits a few seconds at most.
    HPX_CXX_EXPORT HPX_EXPORT int force_disconnect(hpx::id_type const& locality,
        hpx::chrono::steady_duration shutdown_timeout,
        hpx::error_code& ec = throws);
#endif

    /// \brief Stop the runtime system
    ///
    /// \returns            The function returns the value, which has been
    ///                     returned from the user supplied main HPX function
    ///                     (usually `hpx_main`).
    ///
    /// This function will block and wait for this locality to finish executing
    /// before returning to the caller. It should be the last HPX-function
    /// called on every locality. This function should be used only if the
    /// runtime system was started using `hpx::start`.
    ///
    HPX_CXX_EXPORT HPX_EXPORT int stop(hpx::error_code& ec = throws);
}    // namespace hpx

#include <hpx/config/warnings_suffix.hpp>
