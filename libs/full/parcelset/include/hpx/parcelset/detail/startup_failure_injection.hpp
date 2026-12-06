//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// Test-only startup decode failure injection (Addresses #8278 investigation).
// Active only in HPX_DEBUG builds. No-op otherwise.

#pragma once

#include <hpx/config.hpp>
#include <cstddef>

#if defined(HPX_DEBUG)

namespace hpx::parcelset::detail
{
    // Returns true only for the first qualifying root decode while
    // hpx.startup.inject_decode_error=1 and state < running.
    HPX_CXX_EXPORT HPX_EXPORT bool inject_decode_error_should_fire(
        std::size_t parcel_count) noexcept;

    // O2: prints if the injected exception left hpx::report_error.
    HPX_CXX_EXPORT HPX_EXPORT void injection_report_returned() noexcept;

    // Read by the regression test to tell "injection ran" from "other -1".
    HPX_CXX_EXPORT HPX_EXPORT bool injection_has_fired() noexcept;
}    // namespace hpx::parcelset::detail

#endif    // HPX_DEBUG
