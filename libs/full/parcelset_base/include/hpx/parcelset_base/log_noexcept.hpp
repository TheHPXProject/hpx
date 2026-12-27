//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

// Logging in the parcel layer where nothing may throw: on a thread of the
// parcelport, in a handler that completes a parcel, or in a noexcept
// function. Building the message, writing it and logging it all allocate, so
// each may throw; such a failure is dropped.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/modules/errors.hpp>
#include <hpx/modules/logging.hpp>
#include <hpx/modules/runtime_local.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <exception>
#endif

namespace hpx::parcelset::detail {

    // Logs the message make_message() returns to the parcel log at the given
    // level. make_message is called only if that level is enabled, and inside
    // the guard, so building the message may throw as well.
    HPX_CXX_EXPORT template <typename MakeMessage>
    void log_message(hpx::util::logging::level const lvl,
        MakeMessage&& make_message) noexcept
    {
        // try_catch_exception_ptr: the exception is dropped outside the catch
        // block, logging may yield
        hpx::detail::try_catch_exception_ptr(
            [&] {
                // the LPT_ macros take the level as a token
                switch (lvl)
                {
                case hpx::util::logging::level::debug:
                    LPT_(debug).format("{}", make_message());
                    break;

                case hpx::util::logging::level::info:
                    LPT_(info).format("{}", make_message());
                    break;

                case hpx::util::logging::level::warning:
                    LPT_(warning).format("{}", make_message());
                    break;

                default:
                    LPT_(error).format("{}", make_message());
                    break;
                }
            },
            [](std::exception_ptr const&) {});
    }

    HPX_CXX_EXPORT template <typename MakeMessage>
    void log_error(MakeMessage&& make_message) noexcept
    {
        log_message(hpx::util::logging::level::error, make_message);
    }

    // Writes ep to std::cerr, as an exception that isn't rethrown, then logs
    // the message make_message() returns as an error. For an error that would
    // go unnoticed otherwise: the parcel log is disabled by default.
    HPX_CXX_EXPORT template <typename MakeMessage>
    void report_and_log_error(
        std::exception_ptr const& ep, MakeMessage&& make_message) noexcept
    {
        hpx::detail::try_catch_exception_ptr(
            [&] { hpx::detail::report_exception_and_continue(ep); },
            [](std::exception_ptr const&) {});

        log_error(make_message);
    }
}    // namespace hpx::parcelset::detail

#endif
