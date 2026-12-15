//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>

namespace hpx::threads::detail {

    /// The runtime's I/O pool (see get_default_io_service): for work that
    /// may block, which must not run on the workers of a thread pool.
    HPX_CXX_CORE_EXPORT using get_default_io_service_type =
        hpx::function<::asio::io_context*()>;

    /// Install the function that returns the I/O pool's io_context (the
    /// runtime does this when it starts).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT void set_get_default_io_service(
        get_default_io_service_type f);

    /// The I/O pool's io_context, nullptr if there is none (no runtime, or
    /// HPX built without the I/O pool).
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT ::asio::io_context*
    get_default_io_service();
}    // namespace hpx::threads::detail
