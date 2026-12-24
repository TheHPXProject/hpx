//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace hpx::parallel::detail {

    // Swaps the count elements starting at first1 with the count elements
    // starting at first2 and returns the iterators past them. (Both are
    // counted iterators: their iter_swap calls the one of the iterators
    // themselves, which they may customize.)
    HPX_CXX_CORE_EXPORT template <typename FwdIter1, typename FwdIter2>
    constexpr util::in_in_result<FwdIter1, FwdIter2>
    sequential_swap_ranges_n_helper(
        FwdIter1 first1, FwdIter2 first2, std::size_t count)
    {
        auto [last1, last2] = std::ranges::swap_ranges(
            std::counted_iterator(
                first1, static_cast<std::iter_difference_t<FwdIter1>>(count)),
            std::default_sentinel,
            std::counted_iterator(
                first2, static_cast<std::iter_difference_t<FwdIter2>>(count)),
            std::default_sentinel);
        return {last1.base(), last2.base()};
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
}    // namespace hpx::parallel::detail
