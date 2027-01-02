//  Copyright (c) 2020 ETH Zurich
//  Copyright (c) 2019-2023 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_is_sorted_t final
      : hpx::detail::tag_dispatch<sequential_is_sorted_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename Iter, typename Sent, typename PredProj>
        static constexpr bool invoke_default(
            Iter first, Sent last, PredProj&& pred_projected)
        {
            if (first == last)
                return true;

            Iter previous = first;
            while (++first != last)
            {
                if (HPX_INVOKE(pred_projected, *first, *previous))
                    return false;
                previous = first;
            }
            return true;
        }

        template <typename Iter, typename Token, typename PredProj>
        static Iter invoke_default(Iter part_begin, std::size_t part_size,
            Token& tok, PredProj& pred_projected)
        {
            if (part_size == 0)
                return part_begin;

            Iter previous = part_begin;
            Iter current = part_begin;
            ++current;
            util::const_loop_n<ExPolicy>(current, part_size - 1, tok,
                [&previous, &tok, &pred_projected](Iter it)
                    HPX_LAMBDA_FORCEINLINE {
                        if (HPX_INVOKE(pred_projected, *it, *previous++))
                            tok.cancel();
                    });
            return previous;
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename PredProj>
    constexpr bool sequential_is_sorted(
        Iter first, Sent last, PredProj&& pred_projected)
    {
        return sequential_is_sorted_t<policy_kind_t<ExPolicy>>{}(
            first, last, HPX_FORWARD(PredProj, pred_projected));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename PredProj>
    Iter sequential_is_sorted(Iter part_begin, std::size_t part_size,
        Token& tok, PredProj& pred_projected)
    {
        return sequential_is_sorted_t<policy_kind_t<ExPolicy>>{}(
            part_begin, part_size, tok, pred_projected);
    }

    // The sequential parts of is_sorted_until, customization points so that
    // another implementation can take them over where it applies.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_is_sorted_until_t final
      : hpx::detail::tag_dispatch<sequential_is_sorted_until_t<ExPolicy>,
            hpx::detail::no_base>
    {
        // the first element that compares less than the one before it, last
        // if there is none
        template <typename Iter, typename Sent, typename PredProj>
        static constexpr Iter invoke_default(
            Iter first, Sent last, PredProj&& pred_projected)
        {
            if (first == last)
                return first;

            Iter previous = first;
            while (++first != last)
            {
                if (HPX_INVOKE(pred_projected, *first, *previous))
                    return first;
                previous = first;
            }
            return first;
        }

        // one part of the parallel algorithm, whose first element has the
        // index base_idx: cancels tok with the index of the first element
        // that compares less than the one before it, returns the last
        // element of the part
        template <typename Iter, typename Token, typename PredProj>
        static Iter invoke_default(std::size_t base_idx, Iter part_begin,
            std::size_t part_size, Token& tok, PredProj& pred_projected)
        {
            if (part_size == 0)
                return part_begin;

            using reference = std::iter_reference_t<Iter>;

            Iter previous = part_begin;
            Iter current = part_begin;
            ++current;
            util::const_loop_idx_n<ExPolicy>(base_idx + 1, current,
                part_size - 1, tok,
                [&previous, &tok, &pred_projected](reference v, std::size_t idx)
                    HPX_LAMBDA_FORCEINLINE -> void {
                        if (HPX_INVOKE(pred_projected, v, *previous++))
                            tok.cancel(idx);
                    });
            return previous;
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename PredProj>
    constexpr Iter sequential_is_sorted_until(
        Iter first, Sent last, PredProj&& pred_projected)
    {
        return sequential_is_sorted_until_t<policy_kind_t<ExPolicy>>{}(
            first, last, HPX_FORWARD(PredProj, pred_projected));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename PredProj>
    Iter sequential_is_sorted_until(std::size_t base_idx, Iter part_begin,
        std::size_t part_size, Token& tok, PredProj& pred_projected)
    {
        return sequential_is_sorted_until_t<policy_kind_t<ExPolicy>>{}(
            base_idx, part_begin, part_size, tok, pred_projected);
    }

    // Whether sequential_is_sorted_t<ExPolicy> (ExPolicy a policy kind, see
    // policy_kind_t) called for the whole range [first, last) of Iter and Sent
    // with PredProj runs an overload (which specializes this under its own
    // condition). is_sorted calls is_sorted_sequential otherwise, which GCC
    // compiles better for narrow element types than the loop of the
    // dispatch point.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename PredProj>
    struct is_sorted_takes_kernel : std::false_type
    {
    };

    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent,
        typename Compare, typename Proj = hpx::identity>
    constexpr bool is_sorted_sequential(
        Iter first, Sent last, Compare&& comp, Proj&& proj = Proj())
    {
        bool sorted = true;
        if (first != last)
        {
            for (Iter it1 = first, it2 = ++first; it2 != last &&
                ((sorted = !HPX_INVOKE(
                      comp, HPX_INVOKE(proj, *it2), HPX_INVOKE(proj, *it1))));
                it1 = it2++)
            {
                /**/
            }
        }
        return sorted;
    }
}    // namespace hpx::parallel::detail
