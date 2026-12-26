//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/functional.hpp>

#include <hpx/parcelset_base/parcelset_base_fwd.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <system_error>
#endif

namespace hpx::parcelset::policies {

    HPX_CXX_EXPORT struct message_handler
    {
        enum flush_mode
        {
            flush_mode_timer = 0,
            flush_mode_background_work = 1,
            flush_mode_buffer_full = 2
        };

        using write_handler_type = hpx::function<void(
            std::error_code const&, parcelset::parcel const&)>;

        virtual ~message_handler() = default;

        // Hands the parcel to the message handler. The message handler marks
        // the parcel as accepted (parcel::set_accepted) once it holds the
        // parcel together with f (or the parcelport it forwards the parcel to
        // does). An error before that is thrown to the caller, an error after
        // that must be reported through f, exactly once: the caller relies on
        // not seeing both. A message handler that buffers parcels completes
        // the handlers of a buffer whose send fails with the error.
        virtual void put_parcel(parcelset::locality const& dest, parcel p,
            write_handler_type f) = 0;
        virtual bool flush(flush_mode mode, bool stop_buffering = false) = 0;
    };
}    // namespace hpx::parcelset::policies

#endif
