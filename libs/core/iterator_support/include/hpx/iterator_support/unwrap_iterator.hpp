//  Copyright (c) 2025-2026 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/type_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <memory>
#include <type_traits>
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

    // Loops can address elements as it + 1, it + 2, etc. only if copying the
    // iterator is cheap. Copies of an iterator that owns something, like the
    // iterators referring to a partition of a partitioned_vector, update a
    // reference count that is shared by all threads. Contiguous iterators can
    // be replaced by pointers, see get_unwrapped.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    inline constexpr bool has_cheap_offsets_v =
        std::random_access_iterator<Iter> &&
        (std::is_trivially_destructible_v<Iter> ||
            hpx::traits::is_contiguous_iterator_v<Iter>);
}    // namespace hpx::util
