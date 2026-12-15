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
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/util/loop.hpp>

#include <cstddef>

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
                [&previous, &tok, &pred_projected](Iter it) {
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
        return sequential_is_sorted_t<ExPolicy>{}(
            first, last, HPX_FORWARD(PredProj, pred_projected));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename PredProj>
    Iter sequential_is_sorted(Iter part_begin, std::size_t part_size,
        Token& tok, PredProj& pred_projected)
    {
        return sequential_is_sorted_t<ExPolicy>{}(
            part_begin, part_size, tok, pred_projected);
    }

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

    HPX_CXX_CORE_EXPORT template <typename Iter, typename Sent,
        typename Compare, typename Proj = hpx::identity>
    constexpr Iter is_sorted_until_sequential(
        Iter first, Sent last, Compare&& comp, Proj&& proj = Proj())
    {
        if (first != last)
        {
            Iter it1 = first;
            Iter it2 = ++first;
            for (; it2 != last &&
                !HPX_INVOKE(
                    comp, HPX_INVOKE(proj, *it2), HPX_INVOKE(proj, *it1));
                it1 = it2++)
            {
                /**/
            }

            return it2;
        }
        return first;
    }
}    // namespace hpx::parallel::detail
