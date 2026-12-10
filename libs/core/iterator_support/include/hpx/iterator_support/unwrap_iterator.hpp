//  Copyright (c) 2025-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/type_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <memory>
#endif

namespace hpx::util {

    HPX_CXX_CORE_EXPORT template <typename Iter>
    HPX_FORCEINLINE constexpr auto get_unwrapped(Iter it) noexcept
    {
        // is_contiguous_iterator_v is true for pointers
        if constexpr (hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            return std::to_address(it);
        }
        else
        {
            return it;
        }
    }
}    // namespace hpx::util
