//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2016 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/errors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/runtime_local.hpp>
#include <hpx/modules/tag_invoke.hpp>
#include <hpx/modules/type_support.hpp>

#include <hpx/async_distributed/continuation_fwd.hpp>
#include <hpx/async_distributed/detail/locality_disconnected.hpp>

#include <cstdlib>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#include <utility>
#endif

namespace hpx::actions {

    namespace detail {

        HPX_CXX_EXPORT template <typename Result, typename RemoteResult>
        void trigger_error(typed_continuation<Result, RemoteResult> const& cont,
            std::exception_ptr const& ex) noexcept
        {
            hpx::detail::try_catch_exception_ptr(
                [&] {
                    // make sure hpx::exceptions are propagated back to the client
                    cont.trigger_error(ex);
                },
                [&](std::exception_ptr const&) {
                    if (hpx::detail::locality_is_disconnected(cont.get_id()))
                    {
                        // ignore any errors as locality is now unreachable
                        return;
                    }
                    std::abort();    // nothing we can do here
                });
        }

        // Deliver the result (or the completion) of an action to the
        // destination of the continuation by invoking \a send.
        //
        // An exception thrown while delivering isn't sent to the destination
        // of the continuation as an error. Sending the value may have failed
        // after the parcel carrying it was handed on (a message handler or a
        // parcelport that throws after it took the parcel): the value still
        // arrives then, and an error sent after it would complete the LCO a
        // second time. The first message completes it, and an LCO may be gone
        // by then (a promise deletes itself once it has its value, see
        // promise_base.hpp), so the second message would reach a deleted
        // object. The sender can't tell whether the value went out.
        //
        // Instead, the error is reported locally, as the parcel layer does
        // for a parcel that fails after it was handed on (its error reaches
        // the parcel's write handler, never the destination either). If
        // the value didn't go out, the destination doesn't learn about the
        // failure, just as it doesn't when the parcel is lost later.
        HPX_CXX_EXPORT template <typename Continuation, typename F>
        void deliver(Continuation const& cont, F&& send) noexcept
        {
            hpx::detail::try_catch_exception_ptr(
                HPX_FORWARD(F, send), [&](std::exception_ptr const& ep) {
                    if (hpx::detail::locality_is_disconnected(cont.get_id()))
                    {
                        // ignore any errors as locality is now unreachable
                        return;
                    }

                    // Reporting must not throw either: this runs in a
                    // noexcept function, and the action has completed
                    // already. If writing the report fails, there is nothing
                    // left to do.
                    hpx::detail::try_catch_exception_ptr(
                        [&] {
                            LLCO_(error).format(
                                "actions::trigger: delivering the result to "
                                "{} failed: {}",
                                cont.get_id(), hpx::get_error_what(ep));
                            hpx::detail::report_exception_and_continue(ep);
                        },
                        [](std::exception_ptr const&) {});
                });
        }
    }    // namespace detail

    ///////////////////////////////////////////////////////////////////////////
    /// \brief Invoke \a f with the given arguments and forward its result to
    ///        \a cont.
    ///
    /// On success, the result of invoking \a f is passed to
    /// \a cont.trigger_value(). If invoking \a f throws, the exception is
    /// forwarded to the destination instead by calling
    /// \a cont.trigger_error() so that hpx::exceptions are propagated back
    /// to the client.
    ///
    /// An exception thrown by \a cont.trigger_value() itself, while the
    /// result is being delivered, is reported locally and not forwarded to
    /// the destination: the value may have been sent already, and the
    /// destination must not be completed twice.
    ///
    /// \param cont The continuation that either the result or an exception
    ///             is delivered to.
    /// \param f    The callable to invoke.
    /// \param vs   The arguments to invoke \a f with.
    HPX_CXX_EXPORT template <typename Result, typename RemoteResult, typename F,
        typename... Ts>
    void trigger(typed_continuation<Result, RemoteResult>&& cont, F&& f,
        Ts&&... vs) noexcept
    {
        hpx::detail::try_catch_exception_ptr(
            [&] {
                // An exception thrown while computing the result (or while
                // converting it to the type sent to the destination) is the
                // action's error: nothing was sent yet, the destination gets
                // the error instead of the value.
                RemoteResult result =
                    HPX_INVOKE(HPX_FORWARD(F, f), HPX_FORWARD(Ts, vs)...);

                // Delivering the value doesn't throw, see detail::deliver.
                detail::deliver(
                    cont, [&] { cont.trigger_value(HPX_MOVE(result)); });
            },
            [&](std::exception_ptr const& ep) {
                // make sure hpx::exceptions are propagated back to the client
                detail::trigger_error(cont, ep);
            });
    }

    /// \brief Invoke \a f with the given arguments and notify \a cont of
    ///        completion. Overload for when the return type is "void" aka
    ///        util::unused_type.
    ///
    /// On success, \a cont.trigger() is called to signal completion. If
    /// invoking \a f throws, the exception is forwarded to the destination
    /// instead by calling \a cont.trigger_error() so that hpx::exceptions are
    /// propagated back to the client.
    ///
    /// An exception thrown by \a cont.trigger() itself is reported locally
    /// and not forwarded to the destination: the notification may have been
    /// sent already, and the destination must not be completed twice.
    ///
    /// \param cont The continuation that completion or an exception is
    ///             delivered to.
    /// \param f    The callable to invoke.
    /// \param vs   The arguments to invoke \a f with.
    HPX_CXX_EXPORT template <typename Result, typename F, typename... Ts>
    void trigger(typed_continuation<Result, util::unused_type>&& cont, F&& f,
        Ts&&... vs) noexcept
    {
        hpx::detail::try_catch_exception_ptr(
            [&] {
                // an exception from the action itself goes to the destination
                HPX_INVOKE(HPX_FORWARD(F, f), HPX_FORWARD(Ts, vs)...);

                // Signaling the completion doesn't throw, see
                // detail::deliver.
                detail::deliver(cont, [&] { cont.trigger(); });
            },
            [&](std::exception_ptr const& ep) {
                // make sure hpx::exceptions are propagated back to the client
                detail::trigger_error(cont, ep);
            });
    }
}    // namespace hpx::actions
