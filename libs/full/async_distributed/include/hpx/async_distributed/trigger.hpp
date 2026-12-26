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
#include <hpx/modules/naming_base.hpp>
#include <hpx/modules/parcelset_base.hpp>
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

        // Forward the exception \a ep, thrown while running an action or
        // while delivering its result, to the destination of \a cont.
        //
        // Delivering the value may have thrown after the parcel carrying it
        // was handed on (a message handler or a parcelport that throws after
        // it took the parcel): the value still arrives then, and an error
        // sent after it would complete the LCO a second time. The first
        // message completes it, and an LCO may be gone by then (a promise
        // deletes itself once it has its value, see promise_base.hpp), so the
        // second message would reach a deleted object. The parcel layer tells
        // such an exception apart (see parcelset/detail/handed_on_error.hpp).
        // It is reported here instead, as the parcel layer does for a parcel
        // that fails later (its error reaches the parcel's write handler,
        // never the destination either).
        //
        // Any other exception still goes to the destination: one thrown by
        // the action, or by a continuation callback before it sent anything.
        HPX_CXX_EXPORT template <typename Result, typename RemoteResult>
        void forward_error(typed_continuation<Result, RemoteResult> const& cont,
            std::exception_ptr const& ep) noexcept
        {
#if defined(HPX_HAVE_NETWORKING)
            hpx::id_type const& id = cont.get_id();
            if (parcelset::detail::report_if_handed_on(ep,
                    id ? naming::get_locality_id_from_id(id) :
                         naming::invalid_locality_id))
            {
                return;
            }
#endif
            // make sure hpx::exceptions are propagated back to the client
            trigger_error(cont, ep);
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
    /// An exception that left the parcel layer after the parcel carrying
    /// the value was handed on is reported locally and not forwarded to the
    /// destination: the value may arrive anyway, and the destination must
    /// not be completed twice.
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
                cont.trigger_value(
                    HPX_INVOKE(HPX_FORWARD(F, f), HPX_FORWARD(Ts, vs)...));
            },
            [&](std::exception_ptr const& ep) {
                detail::forward_error(cont, ep);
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
    /// An exception that left the parcel layer after the parcel carrying
    /// the notification was handed on is reported locally and not forwarded
    /// to the destination: the notification may arrive anyway, and the
    /// destination must not be completed twice.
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
                HPX_INVOKE(HPX_FORWARD(F, f), HPX_FORWARD(Ts, vs)...);
                cont.trigger();
            },
            [&](std::exception_ptr const& ep) {
                detail::forward_error(cont, ep);
            });
    }
}    // namespace hpx::actions
