//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file handed_on_error.hpp

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#endif

namespace hpx::parcelset::detail {
    /// \cond NOINTERNAL

    // Sending a parcel can throw after the parcel was handed on: a message
    // handler or a parcelport takes it and throws afterwards. The parcel may
    // still be delivered then. A caller that reacts to the exception by
    // sending something else to the same destination (an action's
    // continuation sends the error to its LCO, see hpx::actions::trigger)
    // would complete that destination a second time.
    //
    // The parcel handler records such an exception right before it lets it
    // propagate (set_handed_on_error), and the caller asks whether the
    // exception it caught is the one recorded (report_if_handed_on).
    //
    // The record is kept per (operating system) thread and identifies the
    // exception object: an exception that propagates up to the caller is the
    // same object, an exception that was translated on the way isn't
    // recognized. The exception unwinds synchronously from the parcel
    // handler to the caller, without suspending the HPX thread, so both run
    // on the same operating system thread.

    // Record \a e as having left the parcel layer after its parcel was handed
    // on.
    HPX_CXX_EXPORT HPX_EXPORT void set_handed_on_error(
        std::exception_ptr const& e) noexcept;

    // Return whether \a e is the exception recorded last on this thread by
    // set_handed_on_error, and forget the record if it is. Such an exception
    // is reported on this locality (logged and written to std::cerr), as the
    // caller doesn't pass it on: the parcel might be delivered. It isn't
    // reported if the locality the parcel was sent to was disconnected.
    HPX_CXX_EXPORT HPX_EXPORT bool report_if_handed_on(
        std::exception_ptr const& e,
        std::uint32_t destination_locality_id) noexcept;

    /// \endcond
}    // namespace hpx::parcelset::detail

#endif
