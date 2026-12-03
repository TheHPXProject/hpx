//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>
#include <hpx/threading_base/detail/get_default_io_service.hpp>

#include <asio/io_context.hpp>

#include <utility>

namespace hpx::threads::detail {

    static get_default_io_service_type get_default_io_service_f;

    void set_get_default_io_service(get_default_io_service_type f)
    {
        get_default_io_service_f = HPX_MOVE(f);
    }

    ::asio::io_context* get_default_io_service()
    {
        return get_default_io_service_f ? get_default_io_service_f() : nullptr;
    }
}    // namespace hpx::threads::detail
