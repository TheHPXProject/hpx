//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#endif

namespace hpx::parallel::detail {

    // Swaps the count elements starting at first with the count elements
    // before last in mirrored order: first[i] with last[-1 - i]. (A loop of
    // std::ranges::iter_swap of the iterators themselves, which may
    // customize it: std::ranges::swap_ranges with a std::reverse_iterator
    // for the second range would swap the elements without it.)
    HPX_CXX_CORE_EXPORT template <typename BidirIter>
    constexpr void sequential_reverse_n_helper(
        BidirIter first, BidirIter last, std::size_t count)
    {
        for (/* */; count != 0; --count)
        {
            --last;
            std::ranges::iter_swap(first, last);
            ++first;
        }
    }

    // The dispatch point of the loop over count element pairs, which the
    // datapar kernel overloads (see hpx/parallel/datapar/reverse.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_reverse_n_t final
      : hpx::detail::tag_dispatch<sequential_reverse_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename BidirIter>
        static constexpr void invoke_default(
            BidirIter first, BidirIter last, std::size_t count)
        {
            sequential_reverse_n_helper(first, last, count);
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_reverse_n_t<policy_kind_t<ExPolicy>>
        sequential_reverse_n =
            sequential_reverse_n_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename BidirIter>
    HPX_HOST_DEVICE HPX_FORCEINLINE void sequential_reverse_n(
        BidirIter first, BidirIter last, std::size_t count)
    {
        sequential_reverse_n_t<policy_kind_t<ExPolicy>>{}(first, last, count);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // The chunk function of hpx::reverse: the parts cover the first half of
    // the range, each swaps its elements with those at the mirrored positions
    // in the second half. A named type, so that executors can recognize the
    // chunks.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename BidirIter>
    struct reverse_iteration
    {
        using execution_policy_type = ExPolicy;

        BidirIter last_;

        void operator()(BidirIter part_begin, std::size_t part_size,
            std::size_t global_index) const
        {
            // (random access iterators: their legacy category may be weaker,
            // which std::prev would need)
            sequential_reverse_n<ExPolicy>(part_begin,
                last_ -
                    static_cast<std::iter_difference_t<BidirIter>>(
                        global_index),
                part_size);
        }
    };

    // The same for iterators without random access: the parts are given as zip
    // iterators, of iterators to the first half and reverse iterators to the
    // second half.
    HPX_CXX_CORE_EXPORT struct reverse_zip_iteration
    {
        template <typename Iter>
        constexpr void operator()(
            Iter part_begin, std::size_t part_size, std::size_t) const
        {
            auto iters = part_begin.get_iterator_tuple();
            sequential_reverse_n_helper(
                hpx::get<0>(iters), hpx::get<1>(iters).base(), part_size);
        }
    };
}    // namespace hpx::parallel::detail
