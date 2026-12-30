//  Copyright (c) 2019-2020 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#endif

namespace hpx::parallel::detail {

    // provide implementation of std::rotate supporting iterators/sentinels
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent>
    constexpr void sequential_rotate_helper(
        Iter first, Iter new_first, Sent last)
    {
        // (std::ranges::rotate may bypass an iter_move or iter_swap of the
        // iterators: MSVC's does if the elements are contiguous and trivial)
        if constexpr (std::random_access_iterator<Iter> &&
            std::permutable<Iter> && std::sentinel_for<Sent, Iter> &&
            !hpx::traits::has_custom_iter_move_v<Iter> &&
            !hpx::traits::has_custom_iter_swap_v<Iter, Iter>)
        {
            Iter const last_it = std::ranges::next(new_first, last);
            auto const left = new_first - first;
            // GCC doesn't vectorize std::ranges::rotate for equal halves
            if (left == last_it - new_first)
            {
                for (auto n = left; n > 0; --n)
                {
                    std::ranges::iter_swap(first, new_first);
                    ++first;
                    ++new_first;
                }
            }
            else
            {
                std::ranges::rotate(first, new_first, last_it);
            }
        }
        else
        {
            Iter next = new_first;
            while (first != next)
            {
                std::ranges::iter_swap(first, next);
                ++first;
                ++next;
                if (next == last)
                {
                    next = new_first;
                }
                else if (first == new_first)
                {
                    new_first = next;
                }
            }
        }
    }

    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent>
    constexpr util::in_out_result<Iter, Sent> sequential_rotate(
        Iter first, Iter new_first, Sent last)
    {
        if (first != new_first && new_first != last)
            sequential_rotate_helper(first, new_first, last);

        detail::advance(first, detail::distance(new_first, last));
        return {first, last};
    }
}    // namespace hpx::parallel::detail
