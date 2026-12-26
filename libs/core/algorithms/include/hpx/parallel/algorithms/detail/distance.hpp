//  Copyright (c) 2019-2025 Hartmut Kaiser
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/iterator_support.hpp>

#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    // provide implementation of std::distance supporting iterators/sentinels
    HPX_CXX_CORE_EXPORT template <typename InIterB, typename InIterE>
    constexpr typename std::iterator_traits<InIterB>::difference_type distance(
        InIterB first, InIterE last)
    {
        // we add this since passing in random access iterators
        // as begin and end might not pass the sized sentinel check
        if constexpr (std::is_same_v<InIterB, InIterE> &&
            std::random_access_iterator<InIterB>)
        {
            return last - first;
        }
        else if constexpr (std::sized_sentinel_for<InIterE, InIterB>)
        {
            return last - first;
        }
        else
        {
            typename std::iterator_traits<InIterB>::difference_type offset = 0;
            for (/**/; first != last; ++first)
            {
                ++offset;
            }
            return offset;
        }
    }

    // Return both the distance and the iterator reached at the sentinel.
    HPX_CXX_CORE_EXPORT template <bool NeedEnd = true, typename InIterB,
        typename InIterE>
    constexpr std::pair<typename std::iterator_traits<InIterB>::difference_type,
        InIterB>
    distance_and_end(InIterB first, InIterE last)
    {
        using difference_type =
            typename std::iterator_traits<InIterB>::difference_type;

        if constexpr (std::sized_sentinel_for<InIterE, InIterB>)
        {
            difference_type const count = last - first;
            if constexpr (NeedEnd)
            {
                std::advance(first, count);
            }
            return {count, first};
        }
        else
        {
            difference_type count = 0;
            for (/**/; first != last; ++first)
            {
                ++count;
            }
            return {count, first};
        }
    }
}    // namespace hpx::parallel::detail
