//  Copyright (c) 2019-2020 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_and_get_distance.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/swap_ranges.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <concepts>
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    // The ranges that are rotated by moving their elements. Iterators that swap
    // or move them in their own way, or have proxies for them, aren't.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    concept rotates_by_moves =
        std::random_access_iterator<Iter> && std::permutable<Iter> &&
        std::same_as<std::iter_reference_t<Iter>, std::iter_value_t<Iter>&> &&
        !hpx::traits::has_custom_iter_move_v<Iter> &&
        !hpx::traits::has_custom_iter_swap_v<Iter, Iter>;

    // Whether the elements can be copied to and from uninitialized arrays, some
    // of which are on the stack.
    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr bool rotates_through_buffer_v =
        std::is_trivially_copyable_v<T> && std::copyable<T> &&
        std::is_trivially_default_constructible_v<T> && sizeof(T) <= 256;

    // Moves the elements of the parts of a range by one part: each element
    // i of a part goes to the part before it (stride < 0: after it), those
    // of the first part (stride < 0: the last one) go to the last one. All
    // elements i of the parts are one iteration, independent of the others.
    HPX_CXX_CORE_EXPORT template <typename RandIter>
    struct rotate_parts_iteration
    {
        std::iter_difference_t<RandIter> stride;    // the size of a part
        std::iter_difference_t<RandIter> moves;     // number of parts - 1

        void operator()(RandIter begin, std::size_t count, std::size_t) const
        {
            using value_type = std::iter_value_t<RandIter>;
            using difference_type = std::iter_difference_t<RandIter>;

            // (swapping needs no buffer)
            if (moves == 1)
            {
                sequential_swap_ranges_n<hpx::execution::sequenced_policy>(
                    begin, begin + stride, count);
                return;
            }

            hpx::util::counting_iterator<difference_type> const parts(0);
            if constexpr (rotates_through_buffer_v<value_type>)
            {
                // blocks of elements that are next to each other
                constexpr std::size_t block_size = 1024 / sizeof(value_type);
                value_type block[block_size];
                while (count != 0)
                {
                    auto const n = static_cast<difference_type>(
                        (std::min) (count, block_size));
                    std::copy(begin, begin + n, block);
                    std::for_each(
                        parts, parts + moves, [&](difference_type const k) {
                            RandIter const from = begin + (k + 1) * stride;
                            std::copy(from, from + n, begin + k * stride);
                        });
                    std::copy(block, block + n, begin + moves * stride);
                    begin += n;
                    count -= static_cast<std::size_t>(n);
                }
            }
            else
            {
                std::for_each(parts,
                    parts + static_cast<difference_type>(count),
                    [&](difference_type const i) {
                        RandIter const at = begin + i;
                        value_type value = std::ranges::iter_move(at);
                        std::for_each(
                            parts, parts + moves, [&](difference_type const k) {
                                at[k * stride] = std::ranges::iter_move(
                                    at + (k + 1) * stride);
                            });
                        at[moves * stride] = HPX_MOVE(value);
                    });
            }
        }
    };

    // Rotates [first, last) on one core. The longer part consists of a number of
    // parts as long as the shorter one, and a rest: moving each of them by one
    // part leaves the shorter part and the rest to be rotated. A short part goes
    // through a buffer, equal parts are swapped.
    HPX_CXX_CORE_EXPORT template <typename RandIter>
    void sequential_rotate_by_moves(
        RandIter first, RandIter new_first, RandIter last)
    {
        using value_type = std::iter_value_t<RandIter>;
        using difference_type = std::iter_difference_t<RandIter>;

        // (all positions follow from first, as for the reversals)
        new_first = first + (new_first - first);

        constexpr difference_type buffer_size = 4096 / sizeof(value_type);
        while (first != new_first && new_first != last)
        {
            difference_type const left = new_first - first;
            difference_type const right = last - new_first;
            if (left <= buffer_size && left < right)
            {
                value_type buffer[buffer_size];
                std::copy(first, new_first, buffer);
                std::copy(
                    buffer, buffer + left, std::copy(new_first, last, first));
                return;
            }
            if (right <= buffer_size && right < left)
            {
                value_type buffer[buffer_size];
                std::copy(new_first, last, buffer);
                std::copy_backward(buffer, buffer + right,
                    std::copy_backward(first, new_first, last));
                return;
            }

            if (left <= right)
            {
                difference_type const moves = right / left;
                rotate_parts_iteration<RandIter>{left, moves}(
                    first, static_cast<std::size_t>(left), 0);
                first += moves * left;
                new_first = first + left;
            }
            else
            {
                difference_type const moves = left / right;
                rotate_parts_iteration<RandIter>{-right, moves}(
                    first + left, static_cast<std::size_t>(right), 0);
                last -= moves * right;
                new_first = last - right;
            }
        }
    }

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
            if constexpr (rotates_by_moves<Iter> &&
                rotates_through_buffer_v<std::iter_value_t<Iter>>)
            {
                if (!std::is_constant_evaluated())
                {
                    sequential_rotate_by_moves(first, new_first, last_it);
                    return;
                }
            }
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
    constexpr util::in_out_result<Iter, Iter> sequential_rotate(
        Iter first, Iter new_first, Sent last)
    {
        if (first != new_first && new_first != last)
            sequential_rotate_helper(first, new_first, last);

        Iter end = new_first;
        auto const size_right = detail::advance_and_get_distance(end, last);
        detail::advance(first, size_right);
        return {first, end};
    }
}    // namespace hpx::parallel::detail
