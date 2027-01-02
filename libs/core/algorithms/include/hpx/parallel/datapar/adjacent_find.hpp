//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/concepts.hpp>
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/parallel/algorithms/detail/adjacent_find.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/datapar/iteration_factors.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Whether pred holds for the elements (or packs) of two zipped ranges (a
    // type of its own to be inlined always, see datapar_zip_differs).
    HPX_CXX_CORE_EXPORT template <typename Pred>
    struct datapar_zip_matches
    {
        Pred& pred;

        template <typename Tuple>
        HPX_FORCEINLINE constexpr auto operator()(Tuple const& t) const
        {
            return pred(hpx::get<0>(t), hpx::get<1>(t));
        }
    };

    template <typename Pred>
    datapar_zip_matches(Pred&) -> datapar_zip_matches<Pred>;

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_adjacent_find
    {
        template <typename InIter, typename Sent_, typename PredProj>
        static InIter call(InIter first, Sent_ last, PredProj&& pred_projected)
        {
            if (first == last)
                return first;

            InIter next = first;
            ++next;

            auto zip_iter = hpx::util::zip_iterator(first, next);
            std::size_t const count =
                hpx::parallel::detail::distance(first, last);
            util::cancellation_token<std::size_t> tok(count);

            call(0, zip_iter, count - 1, tok,
                std::forward<PredProj>(pred_projected));

            // (count if nothing was found, the end of the range)
            std::advance(first, tok.get_data());
            return first;
        }

        template <typename ZipIter, typename Token, typename PredProj>
        static constexpr void call(std::size_t base_idx, ZipIter part_begin,
            std::size_t part_count, Token& tok, PredProj&& pred_projected)
        {
            if (tok.was_cancelled(base_idx))
                return;

            // stops at the first pair of equal elements
            std::size_t const pos = util::const_loop_find_n<ExPolicy>(
                part_begin, part_count, datapar_zip_matches{pred_projected});
            if (pos != part_count)
                tok.cancel(base_idx + pos);
        }
    };

    // The vectorpack policies take the kernel where the iterators and the
    // predicate allow it (datapar_zip_predicate_applies). The other policies
    // take it, with datapar_kernel_policy_t<ExPolicy>, where
    // datapar_equality_applies accepts the call; a known comparison is then
    // replaced by the operation of hpx::parallel::detail that compares packs,
    // a predicate marked with hpx::simd_safe is called with packs (see
    // datapar/known_operations.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent_, typename PredProj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies<ExPolicy, InIter, InIter, PredProj>())
    constexpr InIter hpx_invoke(sequential_adjacent_find_t<ExPolicy>,
        InIter first, Sent_ last, PredProj&& pred_projected)
    {
        using zip_iterator = hpx::util::zip_iterator<InIter, InIter>;
        if constexpr (datapar_zip_predicate_applies<ExPolicy, zip_iterator,
                          PredProj>())
        {
            return datapar_adjacent_find<
                datapar_kernel_policy_t<ExPolicy>>::call(first, last,
                datapar_zip_predicate_of<zip_iterator>(
                    std::forward<PredProj>(pred_projected)));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));

            return sequential_adjacent_find<base_policy_type>(
                first, last, std::forward<PredProj>(pred_projected));
        }
    }

    // Where the parts take the kernel, an iteration has the kernel's cost
    // (iteration_factors::adjacent_find_kernel) instead of that of the
    // element-wise loop (iteration_factors::adjacent_find; see
    // parts_iteration_cost).
    template <typename ExPolicy, typename ZipIter, typename PredProj>
        requires(
            (hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
                datapar_equality_applies_zip_v<ExPolicy, ZipIter, PredProj>) &&
            datapar_zip_predicate_applies<ExPolicy, ZipIter, PredProj>())
    struct parts_iteration_cost<sequential_adjacent_find_t<ExPolicy>, ZipIter,
        PredProj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::adjacent_find_kernel;
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIter,
        typename Token, typename PredProj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies_zip_v<ExPolicy, ZipIter, PredProj>)
    constexpr void hpx_invoke(sequential_adjacent_find_t<ExPolicy>,
        std::size_t base_idx, ZipIter part_begin, std::size_t part_count,
        Token& tok, PredProj&& pred_projected)
    {
        if constexpr (datapar_zip_predicate_applies<ExPolicy, ZipIter,
                          PredProj>())
        {
            return datapar_adjacent_find<
                datapar_kernel_policy_t<ExPolicy>>::call(base_idx, part_begin,
                part_count, tok,
                datapar_zip_predicate_of<ZipIter>(
                    std::forward<PredProj>(pred_projected)));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));

            return sequential_adjacent_find<base_policy_type>(base_idx,
                part_begin, part_count, tok,
                std::forward<PredProj>(pred_projected));
        }
    }

    // (see parts_call_with_packs)
    template <typename ExPolicy, typename ZipIter, typename PredProj>
        requires(datapar_equality_applies_zip_v<ExPolicy, ZipIter, PredProj>)
    struct parts_call_with_packs<sequential_adjacent_find_t<ExPolicy>, ZipIter,
        PredProj> : std::true_type
    {
    };
}    // namespace hpx::parallel::detail

#endif
