/*=============================================================================
    Copyright (c) 2014 Anton Bikineev

    SPDX-License-Identifier: BSL-1.0
    Distributed under the Boost Software License, Version 1.0. (See accompanying
    file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
=============================================================================*/
#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/format.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <string>
#include <type_traits>
#endif

namespace hpx::util {

    HPX_CXX_CORE_EXPORT template <typename DestType, typename Config,
        std::enable_if_t<!std::is_same_v<DestType, std::string>, bool> = false>
    DestType get_entry_as(
        Config const& config, std::string const& key, DestType const& dflt)
    {
        std::string const& entry = config.get_entry(key, "");
        if (entry.empty())
            return dflt;
        return from_string<DestType>(entry, dflt);
    }

    HPX_CXX_CORE_EXPORT template <typename DestType, typename Config,
        std::enable_if_t<std::is_same_v<DestType, std::string>, bool> = false>
    DestType get_entry_as(
        Config const& config, std::string const& key, DestType const& dflt)
    {
        return config.get_entry(key, dflt);
    }
}    // namespace hpx::util
