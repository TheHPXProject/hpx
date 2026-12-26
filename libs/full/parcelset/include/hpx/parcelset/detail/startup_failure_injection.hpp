//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// Debug-only startup decode failure injection used by a regression test.

#pragma once

#include <hpx/config.hpp>
#include <cstddef>

#if defined(HPX_DEBUG)

namespace hpx::parcelset::detail {
    HPX_CXX_EXPORT HPX_EXPORT void reset_startup_failure_injection() noexcept;

    // Returns true only for the first qualifying root decode while
    // hpx.startup.inject_decode_error=1 and state < running.
    HPX_EXPORT bool inject_decode_error_should_fire(
        std::size_t parcel_count) noexcept;

    // Records that the injected decode error escaped report_error().
    HPX_EXPORT void injection_report_returned() noexcept;

    // Read by the regression test to tell "injection ran" from "other -1".
    HPX_CXX_EXPORT HPX_EXPORT bool injection_has_fired() noexcept;
}    // namespace hpx::parcelset::detail

#endif    // HPX_DEBUG
