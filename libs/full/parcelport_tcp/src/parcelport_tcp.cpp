//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#include <hpx/config.hpp>

#if defined(HPX_HAVE_NETWORKING) && defined(HPX_HAVE_PARCELPORT_TCP)
#include <hpx/modules/plugin.hpp>
#include <hpx/modules/resource_partitioner.hpp>

#include <hpx/modules/plugin_factories.hpp>
#include <hpx/parcelport_tcp/connection_handler.hpp>

// Inject additional configuration data into the factory registry for this type.
// This information ends up in the system wide configuration database under the
// plugin specific section:
//
//      [hpx.parcel.tcp]
//      ...
//      priority = 1
//
template <>
struct hpx::traits::plugin_config_data<
    hpx::parcelset::policies::tcp::connection_handler>
{
    static constexpr char const* priority() noexcept
    {
        return "1";
    }

    static constexpr void init(int* /* argc */, char*** /* argv */,
        util::command_line_handling& /* cfg */) noexcept
    {
    }

    // by default no additional initialization using the resource
    // partitioner is required
    static constexpr void init(hpx::resource::partitioner&) noexcept {}

    static constexpr void destroy() noexcept {}

    // the time limit (in milliseconds) for one attempt to connect to a
    // locality that has several addresses, 0 leaves it to the operating
    // system (see connection_handler::create_connection)
    static constexpr char const* call() noexcept
    {
        return "connect_timeout = ${HPX_PARCEL_TCP_CONNECT_TIMEOUT:10000}"
               "\nflush_timeout = ${HPX_PARCEL_TCP_FLUSH_TIMEOUT:30000}";
    }
};    // namespace hpx::traits

HPX_REGISTER_PARCELPORT(hpx::parcelset::policies::tcp::connection_handler, tcp)

#endif
