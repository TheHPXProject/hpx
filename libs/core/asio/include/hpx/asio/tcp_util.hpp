//  Copyright (c) 2007-2026 Hartmut Kaiser
//  Copyright (c) 2011      Bryce Lelbach
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <vector>
#endif

namespace hpx::util {

    ///////////////////////////////////////////////////////////////////////////
    // return the public IP address of the local node
    HPX_CXX_CORE_EXPORT [[nodiscard]] HPX_CORE_EXPORT std::string
    resolve_public_ip_address();

    ///////////////////////////////////////////////////////////////////////
    // Take an ip v4 or v6 address and "standardize" it for comparison checks
    HPX_CXX_CORE_EXPORT [[nodiscard]] HPX_CORE_EXPORT std::string
    cleanup_ip_address(std::string const& addr);

    ///////////////////////////////////////////////////////////////////////
    // Addresses are supposed to have the format <hostname>[:port]
    //
    // A locality reachable on more than one network gives a comma separated
    // list: <hostname>[:port],<hostname>[:port],... The port given with any
    // of the entries applies to all of them (all addresses share one port);
    // two entries that give different ports are an error. 'host' receives the
    // list of host names, again separated by commas.
    HPX_CXX_CORE_EXPORT HPX_CORE_EXPORT bool split_ip_address(
        std::string const& v, std::string& host, std::uint16_t& port);

    ///////////////////////////////////////////////////////////////////////
    // Split a comma separated list of addresses ("host1,host2") into its
    // entries. Blanks around the entries are removed and empty entries are
    // skipped, so a single address gives a list with exactly that address.
    HPX_CXX_CORE_EXPORT [[nodiscard]] HPX_CORE_EXPORT std::vector<std::string>
    split_address_list(std::string const& addresses);

    // The inverse of split_address_list: the entries separated by commas.
    HPX_CXX_CORE_EXPORT [[nodiscard]] HPX_CORE_EXPORT std::string
    join_address_list(std::vector<std::string> const& addresses);
}    // namespace hpx::util
