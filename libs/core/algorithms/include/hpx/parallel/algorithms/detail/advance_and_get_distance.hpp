//  Copyright (c) 2019-2025 Hartmut Kaiser
//  Copyright (c) 2021 Akhil J Nair
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/modules/execution.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>

#include <hpx/config.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    // helper facility to both advance the iterator to the sentinel and return the
    // distance
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent>
    constexpr typename std::iterator_traits<Iter>::difference_type
    advance_and_get_distance(Iter& first, Sent last)
    {
        using difference_type =
            typename std::iterator_traits<Iter>::difference_type;

        // we add this since passing in random access iterators
        // as begin and end might not pass the sized sentinel check
        if constexpr (std::is_same_v<Iter, Sent>)
        {
            if constexpr (std::random_access_iterator<Iter>)
            {
                difference_type offset = last - first;
                first = last;
                return offset;
            }
            else
            {
                difference_type offset =
                    parallel::detail::distance(first, last);
                first = last;
                return offset;
            }
        }
        else if constexpr (std::sized_sentinel_for<Sent, Iter>)
        {
            difference_type offset = last - first;
            std::advance(first, offset);
            return offset;
        }
        else
        {
            difference_type offset = 0;
            for (/**/; first != last; ++first)
            {
                ++offset;
            }
            return offset;
        }
    }
}    // namespace hpx::parallel::detail
