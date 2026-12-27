//  Copyright (c) 2007-2024 Hartmut Kaiser
//  Copyright (c) 2014-2015 Thomas Heller
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING)
#include <hpx/parcelset_base/parcel_interface.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <system_error>
#endif

namespace hpx::parcelset::detail {

    // Completes a parcel that was routed on from here (see
    // parcelset::route_migrated_parcel). If that failed, p is that parcel,
    // otherwise the one of the route action, or empty.
    void HPX_EXPORT parcel_route_handler(
        std::error_code const& ec, parcelset::parcel const& p);
}    // namespace hpx::parcelset::detail

#endif
