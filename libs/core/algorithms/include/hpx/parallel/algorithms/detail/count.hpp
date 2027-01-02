//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // The sequential dispatch point of count and count_if, a template on the
    // kind of the policy only (see policy_kind_t): the number of elements of a
    // range, given by its end or by its number of elements, for which the
    // predicate holds.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_count_t final
      : hpx::detail::tag_dispatch<sequential_count_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iter, typename Sent, typename Pred, typename Proj>
            requires(std::sentinel_for<Sent, Iter>)
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr std::iterator_traits<
            Iter>::difference_type
        invoke_default(Iter first, Sent last, Pred& pred, Proj& proj)
        {
            typename std::iterator_traits<Iter>::difference_type result = 0;
            util::const_loop(ExPolicy{}, first, last,
                [&](auto const& curr) mutable HPX_LAMBDA_FORCEINLINE {
                    result += traits::count_bits(
                        HPX_INVOKE(pred, HPX_INVOKE(proj, *curr)));
                });
            return result;
        }

        template <typename Iter, typename Pred, typename Proj>
        HPX_HOST_DEVICE HPX_FORCEINLINE static constexpr std::iterator_traits<
            Iter>::difference_type
        invoke_default(
            Iter part_begin, std::size_t part_size, Pred& pred, Proj& proj)
        {
            typename std::iterator_traits<Iter>::difference_type result = 0;
            util::const_loop_n<ExPolicy>(part_begin, part_size,
                [&](auto const& curr) mutable HPX_LAMBDA_FORCEINLINE {
                    result += traits::count_bits(
                        HPX_INVOKE(pred, HPX_INVOKE(proj, *curr)));
                });
            return result;
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_count_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::count;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_count_t<policy_kind_t<ExPolicy>>
        sequential_count = sequential_count_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto sequential_count(
        Args&&... args)
    {
        return sequential_count_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Args, args)...);
    }
#endif
}    // namespace hpx::parallel::detail
