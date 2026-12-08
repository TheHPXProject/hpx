//  Copyright (c) 2026 GREYNINJA9
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//
// Public test-facing query for the startup decode failure injection hook.
// Active only in HPX_DEBUG builds. No-op otherwise.
// Regression tests must include this header, not the detail header.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_DEBUG)

namespace hpx::parcelset {
    // Returns true only for the first qualifying root decode while
    // hpx.startup.inject_decode_error=1 and state < running.
    // Read by the regression test to tell "injection ran" from "other -1".
    HPX_CXX_EXPORT HPX_EXPORT bool injection_has_fired() noexcept;
}    // namespace hpx::parcelset

#endif    // HPX_DEBUG
