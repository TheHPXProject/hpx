//  Copyright (c) 2007-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/format.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <map>
#include <string>
#include <vector>
#endif

#include <hpx/config/warnings_prefix.hpp>

namespace hpx::util {

    HPX_CXX_CORE_EXPORT struct HPX_CORE_EXPORT manage_config
    {
        using map_type = std::map<std::string, std::string>;

        explicit manage_config(std::vector<std::string> const& cfg);

        void add(std::vector<std::string> const& cfg);

        template <typename T>
        T get_value(std::string const& key, T dflt = T()) const
        {
            auto const it = config_.find(key);
            if (it != config_.end())
                return hpx::util::from_string<T>((*it).second, dflt);
            return dflt;
        }

        map_type config_;
    };
}    // namespace hpx::util

#include <hpx/config/warnings_suffix.hpp>
