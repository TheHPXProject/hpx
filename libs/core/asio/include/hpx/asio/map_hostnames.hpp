//  Copyright (c) 2007-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/modules/functional.hpp>

#include <hpx/config.hpp>
#include <cstdint>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::util {

    ///////////////////////////////////////////////////////////////////////////
    // Try to map a given host name based on the list of mappings read from a
    // file
    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT map_hostnames
    {
        using transform_function_type =
            hpx::function<std::string(std::string const&)>;

        explicit map_hostnames(bool const debug = false) noexcept
          : ipv4_(false)
          , debug_(debug)
        {
        }

        void use_suffix(std::string const& suffix)
        {
            suffix_ = suffix;
        }

        void use_prefix(std::string const& prefix)
        {
            prefix_ = prefix;
        }

        void use_transform(transform_function_type const& f)
        {
            transform_ = f;
        }

        void force_ipv4(bool const f) noexcept
        {
            ipv4_ = f;
        }

        // Map the given host name to its IP address. A comma separated list
        // of host names (a locality that is reachable on several networks) is
        // mapped entry by entry, the result is the list of the addresses.
        [[nodiscard]] std::string map(
            std::string const& host_name, std::uint16_t port) const;

    private:
        // map a single host name
        [[nodiscard]] std::string map_one(
            std::string host_name, std::uint16_t port) const;

        transform_function_type transform_;
        std::string suffix_;
        std::string prefix_;
        bool ipv4_;
        bool debug_;
    };
}    // namespace hpx::util

#include <hpx/config/warnings_suffix.hpp>
