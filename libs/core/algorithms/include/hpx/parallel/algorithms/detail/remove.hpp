//  Copyright (c) 2017 Taeguk Kwon
//  Copyright (c) 2017-2023 Hartmut Kaiser
//  Copyright (c) 2026 Bhoomish Gupta
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/parallel/algorithms/detail/find.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>

#include <cstddef>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    // Moves the elements of [first, last) the predicate doesn't hold for (after
    // the projection) to the front, keeping their order; returns the end of
    // the elements kept.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent, typename Pred,
        typename Proj>
    constexpr Iter sequential_remove_if_helper(
        Iter first, Sent last, Pred& pred, Proj& proj)
    {
        first = sequential_find_if<hpx::execution::sequenced_policy>(
            first, last, pred, proj);

        if (first != last)
        {
            for (Iter i = first; ++i != last;)
            {
                if (!HPX_INVOKE(pred, HPX_INVOKE(proj, *i)))
                {
                    *first++ = std::ranges::iter_move(i);
                }
            }
        }
        return first;
    }

    // Step 1 of the parallel remove_if: stores for each element of a part
    // whether the predicate holds for it (whether it is removed).
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Pred, typename Proj>
    constexpr void sequential_remove_if_flags_helper(Iter part_begin,
        std::size_t part_size, bool* flags, Pred& pred, Proj& proj)
    {
        std::generate_n(flags, part_size, [&]() -> bool {
            bool const removed = static_cast<bool>(
                HPX_INVOKE(pred, HPX_INVOKE(proj, *part_begin)));
            ++part_begin;
            return removed;
        });
    }

    // The first flag of [flags, flags + count) that is set. The flags are
    // bytes, which memchr compares many at a time (std::find is a loop over
    // the flags with some standard libraries).
    HPX_CXX_CORE_EXPORT constexpr bool const* find_first_flag(
        bool const* flags, std::size_t const count) noexcept
    {
#if !defined(HPX_COMPUTE_DEVICE_CODE)
        if constexpr (sizeof(bool) == 1)
        {
            if (!std::is_constant_evaluated())
            {
                void const* const found = std::memchr(flags, 1, count);
                return found != nullptr ? static_cast<bool const*>(found) :
                                          flags + count;
            }
        }
#endif
        return std::find(flags, flags + count, true);
    }

    // Step 2: moves the count elements starting at first whose flag is false
    // to the front, keeping their order; returns the end of the elements
    // kept. The ones before the first flag that is set stay where they are.
    HPX_CXX_CORE_EXPORT template <typename Iter>
    constexpr Iter sequential_remove_flagged_helper(
        Iter first, bool const* flags, std::size_t count)
    {
        bool const* const flags_end = flags + count;
        bool const* const removed = find_first_flag(flags, count);

        Iter dest = std::next(first, removed - flags);
        Iter it = dest;
        std::for_each(removed, flags_end, [&](bool const flag) {
            if (!flag)
            {
                *dest = std::ranges::iter_move(it);
                ++dest;
            }
            ++it;
        });
        return dest;
    }

    // The sequential dispatch point of remove and remove_if, a template on
    // the kind of the policy only (see policy_kind_t). The first form removes
    // the elements of a range the predicate holds for, the others are the
    // steps of the parallel algorithm (see above).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_remove_if_t final
      : hpx::detail::tag_dispatch<sequential_remove_if_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iter, typename Sent, typename Pred, typename Proj>
        static constexpr Iter invoke_default(
            Iter first, Sent last, Pred& pred, Proj& proj)
        {
            return sequential_remove_if_helper(first, last, pred, proj);
        }

        template <typename Iter, typename Pred, typename Proj>
        static constexpr void invoke_default(Iter part_begin,
            std::size_t part_size, bool* flags, Pred& pred, Proj& proj)
        {
            sequential_remove_if_flags_helper(
                part_begin, part_size, flags, pred, proj);
        }

        template <typename Iter>
        static constexpr Iter invoke_default(
            Iter first, bool const* flags, std::size_t count)
        {
            return sequential_remove_flagged_helper(first, flags, count);
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename... Args>
    struct parts_iteration_cost<sequential_remove_if_t<Kind>, Args...>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::remove;
    };

    // The loop above looks for the first element with find_if (see
    // sequential_remove_if_helper).
    template <typename Kind, typename Iter, typename Pred, typename Proj>
    struct parts_call_with_packs<sequential_remove_if_t<Kind>, Iter, Pred, Proj>
      : parts_call_with_packs<
            sequential_find_if_t<hpx::execution::sequenced_policy>, Iter, Pred,
            Proj>
    {
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_remove_if_t<policy_kind_t<ExPolicy>>
        sequential_remove_if =
            sequential_remove_if_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE decltype(auto) sequential_remove_if(
        Args&&... args)
    {
        return sequential_remove_if_t<policy_kind_t<ExPolicy>>{}(
            HPX_FORWARD(Args, args)...);
    }
#endif
}    // namespace hpx::parallel::detail
