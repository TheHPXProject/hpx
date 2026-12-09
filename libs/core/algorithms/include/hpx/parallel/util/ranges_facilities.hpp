//  Copyright (c) 2021 Giannis Gonidelis
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/modules/concepts.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>

#include <hpx/config.hpp>
#include <cstddef>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#endif

namespace hpx::ranges {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename Iter>
    // clang-format off
        requires (
            std::input_iterator<Iter> ||
            std::output_iterator<Iter, hpx::traits::iter_value_t<Iter>>
        )
    // clang-format on
    constexpr Iter next(
        Iter first, hpx::traits::iter_difference_t<Iter> dist = 1)
    {
        std::advance(first, dist);
        return first;
    }

    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent>
    // clang-format off
        requires(
            std::sentinel_for<Sent, Iter> &&
            (std::input_iterator<Iter> ||
                std::output_iterator<Iter, hpx::traits::iter_value_t<Iter>>) )
    // clang-format on
    constexpr Iter next(Iter first, Sent bound)
    {
        return hpx::parallel::detail::advance_to_sentinel(first, bound);
    }

    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent>
    // clang-format off
        requires (
            std::sentinel_for<Sent, Iter> &&
            (std::input_iterator<Iter> ||
                std::output_iterator<Iter, hpx::traits::iter_value_t<Iter>>)
        )
    // clang-format on
    constexpr Iter next(
        Iter first, hpx::traits::iter_difference_t<Iter> n, Sent bound)
    {
        if constexpr (std::sized_sentinel_for<Sent, Iter> &&
            std::random_access_iterator<Iter>)
        {
            if (hpx::parallel::detail::distance(first, bound) <
                static_cast<std::size_t>(n))
            {
                return hpx::parallel::detail::advance_to_sentinel(first, bound);
            }

            hpx::parallel::detail::advance(first, n);
            return first;
        }
        else
        {
            while (n > 0 || first != bound)
            {
                --n;
                ++first;
            }
            return first;
        }
    }
}    // namespace hpx::ranges
