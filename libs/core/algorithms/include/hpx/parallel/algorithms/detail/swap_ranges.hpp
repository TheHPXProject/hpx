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
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#endif

namespace hpx::parallel::detail {

    // Swaps the count elements starting at first1 with the count elements
    // starting at first2 and returns the iterators past them. (A loop: the
    // second range has no end, and counting it in its own difference type
    // could narrow count. ranges::iter_swap calls the iterators' own
    // iter_swap, which they may customize.)
    HPX_CXX_CORE_EXPORT template <typename FwdIter1, typename FwdIter2>
    constexpr util::in_in_result<FwdIter1, FwdIter2>
    sequential_swap_ranges_n_helper(
        FwdIter1 first1, FwdIter2 first2, std::size_t count)
    {
        for (; count != 0; --count, ++first1, ++first2)
        {
            std::ranges::iter_swap(first1, first2);
        }
        return {first1, first2};
    }

    // The dispatch point of the loop over count elements, which the datapar
    // kernel overloads (see hpx/parallel/datapar/swap_ranges.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_swap_ranges_n_t final
      : hpx::detail::tag_dispatch<sequential_swap_ranges_n_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename FwdIter1, typename FwdIter2>
        static constexpr util::in_in_result<FwdIter1, FwdIter2> invoke_default(
            FwdIter1 first1, FwdIter2 first2, std::size_t count)
        {
            return sequential_swap_ranges_n_helper(first1, first2, count);
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_swap_ranges_n_t<policy_kind_t<ExPolicy>>
        sequential_swap_ranges_n =
            sequential_swap_ranges_n_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter1,
        typename FwdIter2>
    HPX_HOST_DEVICE HPX_FORCEINLINE util::in_in_result<FwdIter1, FwdIter2>
    sequential_swap_ranges_n(
        FwdIter1 first1, FwdIter2 first2, std::size_t count)
    {
        return sequential_swap_ranges_n_t<policy_kind_t<ExPolicy>>{}(
            first1, first2, count);
    }
#endif

    ///////////////////////////////////////////////////////////////////////////
    // The chunk function of hpx::swap_ranges: swaps a part of the first range
    // with the elements at the same positions in the second range. A named
    // type, so that executors can recognize the chunks.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter1,
        typename FwdIter2>
    struct swap_ranges_iteration
    {
        using execution_policy_type = ExPolicy;

        FwdIter2 first2_;

        void operator()(FwdIter1 part_begin, std::size_t part_size,
            std::size_t global_index) const
        {
            sequential_swap_ranges_n<ExPolicy>(part_begin,
                std::next(first2_,
                    static_cast<std::iter_difference_t<FwdIter2>>(
                        global_index)),
                part_size);
        }
    };

    // The chunk function of hpx::swap_ranges for iterators without random
    // access: the parts are given as zip iterators. (A loop over the references
    // would have to swap those, which bypasses an iter_swap of the iterators.)
    HPX_CXX_CORE_EXPORT struct iter_swap_iteration
    {
        template <typename Iter>
        constexpr void operator()(
            Iter part_begin, std::size_t part_size, std::size_t) const
        {
            auto iters = part_begin.get_iterator_tuple();
            sequential_swap_ranges_n_helper(
                hpx::get<0>(iters), hpx::get<1>(iters), part_size);
        }
    };
}    // namespace hpx::parallel::detail
