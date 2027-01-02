//  Copyright (c) 2014-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <cstddef>
#include <limits>
#endif

namespace hpx::util {

    HPX_CXX_CORE_EXPORT constexpr std::size_t calculate_fanout(
        std::size_t size, std::size_t const local_fanout) noexcept
    {
        // a power of 1 never reaches size, so the loop below would not
        // terminate
        if (size == 0 || local_fanout <= 1)
            return 1;
        if (size <= local_fanout)
            return size;

        std::size_t fanout = 1;
        size -= local_fanout;
        while (fanout < size)
        {
            if (fanout >
                (std::numeric_limits<std::size_t>::max)() / local_fanout)
                return (std::numeric_limits<std::size_t>::max)();

            fanout *= local_fanout;
        }
        return fanout;
    }
}    // namespace hpx::util
