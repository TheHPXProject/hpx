//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/assert.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/mismatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/datapar/handle_local_exceptions.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>
#include <hpx/parallel/util/detail/algorithm_result.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_mismatch
    {
        template <typename ZipIterator, typename Token, typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void call(std::size_t base_idx,
            ZipIterator it, std::size_t part_count, Token& tok, F&& f)
        {
            if (tok.was_cancelled(base_idx))
                return;

            // stops at the first mismatch
            std::size_t const pos =
                util::const_loop_find_n<ExPolicy>(it, part_count,
                    datapar_zip_differs{f, hpx::identity_v, hpx::identity_v});
            if (pos != part_count)
                tok.cancel(base_idx + pos);
        }

        template <typename Iter1, typename Sent, typename Iter2, typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static auto call(
            Iter1 first1, Sent last1, Iter2 first2, F&& f)
        {
            auto count = hpx::parallel::detail::distance(first1, last1);
            util::cancellation_token<std::size_t> tok(count);
            call(0, hpx::util::zip_iterator(first1, first2), count, tok,
                HPX_FORWARD(F, f));
            std::size_t mismatched = tok.get_data();

            if (mismatched != count)
                std::advance(first1, mismatched);
            else
                first1 = detail::advance_to_sentinel(first1, last1);

            std::advance(first2, mismatched);
            return std::make_pair(first1, first2);
        }
    };

    // The vectorpack policies call the predicate with packs where the
    // iterators and the predicate allow it (datapar_zip_predicate_applies).
    // The other policies run the same kernels with to_simd(policy) where
    // datapar_equality_applies accepts the call; a known comparison is then
    // replaced by the operation of hpx::parallel::detail that compares packs,
    // a predicate marked with hpx::simd_safe is called with packs (see
    // datapar/known_operations.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIterator,
        typename Token, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies_zip_v<ExPolicy, ZipIterator, F>)
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_mismatch_t<ExPolicy>, std::size_t base_idx, ZipIterator it,
        std::size_t part_count, Token& tok, F&& f)
    {
        if constexpr (datapar_zip_predicate_applies<ExPolicy, ZipIterator, F>())
        {
            return datapar_mismatch<datapar_kernel_policy_t<ExPolicy>>::call(
                base_idx, it, part_count, tok,
                datapar_zip_predicate_of<ZipIterator>(HPX_FORWARD(F, f)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_mismatch<base_policy_type>(
                base_idx, it, part_count, tok, HPX_FORWARD(F, f));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Sent, typename Iter2, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::sized_sentinel_for<Sent, Iter1> &&
                datapar_equality_applies<ExPolicy, Iter1, Iter2, F>()))
    HPX_HOST_DEVICE HPX_FORCEINLINE auto hpx_invoke(
        sequential_mismatch_t<ExPolicy>, Iter1 first1, Sent last1, Iter2 first2,
        F&& f)
    {
        using zip_iterator = hpx::util::zip_iterator<Iter1, Iter2>;
        if constexpr (datapar_zip_predicate_applies<ExPolicy, zip_iterator,
                          F>())
        {
            return datapar_mismatch<datapar_kernel_policy_t<ExPolicy>>::call(
                first1, last1, first2,
                datapar_zip_predicate_of<zip_iterator>(HPX_FORWARD(F, f)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_mismatch<base_policy_type>(
                first1, last1, first2, HPX_FORWARD(F, f));
        }
    }

    /////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_mismatch_binary
    {
        template <typename ZipIterator, typename Token, typename F,
            typename Proj1, typename Proj2>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void call1(std::size_t base_idx,
            ZipIterator it, std::size_t part_count, Token& tok, F&& f,
            Proj1&& proj1, Proj2&& proj2)
        {
            if (tok.was_cancelled(base_idx))
                return;

            // stops at the first mismatch
            std::size_t const pos = util::const_loop_find_n<ExPolicy>(
                it, part_count, datapar_zip_differs{f, proj1, proj2});
            if (pos != part_count)
                tok.cancel(base_idx + pos);
        }

        template <typename Iter1, typename Sent1, typename Iter2,
            typename Sent2, typename F, typename Proj1, typename Proj2>
        HPX_HOST_DEVICE HPX_FORCEINLINE static util::in_in_result<Iter1, Iter2>
        call2(Iter1 first1, Sent1 last1, Iter2 first2, Sent2 last2, F&& f,
            Proj1&& proj1, Proj2&& proj2)
        {
            // compare as many elements as the shorter range has
            std::size_t const count =
                (std::min) (static_cast<std::size_t>(
                                hpx::parallel::detail::distance(first1, last1)),
                    static_cast<std::size_t>(
                        hpx::parallel::detail::distance(first2, last2)));

            util::cancellation_token<std::size_t> tok(count);
            call1(0, hpx::util::zip_iterator(first1, first2), count, tok,
                HPX_FORWARD(F, f), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));

            // the position of the first mismatch, or count
            std::size_t const mismatched = tok.get_data();
            std::advance(first1, mismatched);
            std::advance(first2, mismatched);

            if (mismatched == count)
            {
                // no mismatch: the shorter range is exhausted
                HPX_ASSERT(first1 == last1 || first2 == last2);
            }
            return {first1, first2};
        }
    };

    // The vectorpack policies call the predicate with packs where the
    // iterators and the predicate allow it (datapar_zip_predicate_applies).
    // The other policies run the same kernels with to_simd(policy) where
    // datapar_equality_applies accepts the call; a known comparison is then
    // replaced by the operation of hpx::parallel::detail that compares packs,
    // a predicate marked with hpx::simd_safe is called with packs (see
    // datapar/known_operations.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIterator,
        typename Token, typename F, typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies_zip_v<ExPolicy, ZipIterator, F, Proj1,
                Proj2>)
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_mismatch_binary_t<ExPolicy>, std::size_t base_idx,
        ZipIterator it, std::size_t part_count, Token& tok, F&& f,
        Proj1&& proj1, Proj2&& proj2)
    {
        if constexpr (datapar_zip_predicate_applies<ExPolicy, ZipIterator, F,
                          Proj1, Proj2>())
        {
            return datapar_mismatch_binary<
                datapar_kernel_policy_t<ExPolicy>>::call1(base_idx, it,
                part_count, tok,
                datapar_zip_predicate_of<ZipIterator, Proj1, Proj2>(
                    HPX_FORWARD(F, f)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_mismatch_binary<base_policy_type>(base_idx, it,
                part_count, tok, HPX_FORWARD(F, f), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Sent1, typename Iter2, typename Sent2, typename F,
        typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::sized_sentinel_for<Sent1, Iter1> &&
                std::sized_sentinel_for<Sent2, Iter2> &&
                datapar_equality_applies<ExPolicy, Iter1, Iter2, F, Proj1,
                    Proj2>()))
    HPX_HOST_DEVICE HPX_FORCEINLINE util::in_in_result<Iter1, Iter2> hpx_invoke(
        sequential_mismatch_binary_t<ExPolicy>, Iter1 first1, Sent1 last1,
        Iter2 first2, Sent2 last2, F&& f, Proj1&& proj1, Proj2&& proj2)
    {
        using zip_iterator = hpx::util::zip_iterator<Iter1, Iter2>;
        if constexpr (datapar_zip_predicate_applies<ExPolicy, zip_iterator, F,
                          Proj1, Proj2>())
        {
            return datapar_mismatch_binary<
                datapar_kernel_policy_t<ExPolicy>>::call2(first1, last1, first2,
                last2,
                datapar_zip_predicate_of<zip_iterator, Proj1, Proj2>(
                    HPX_FORWARD(F, f)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_mismatch_binary<base_policy_type>(first1, last1,
                first2, last2, HPX_FORWARD(F, f), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));
        }
    }

    // (see parts_call_with_packs)
    template <typename ExPolicy, typename Iter1, typename Iter2, typename F>
        requires(datapar_equality_applies<ExPolicy, Iter1, Iter2, F>())
    struct parts_call_with_packs<sequential_mismatch_t<ExPolicy>, Iter1, Iter2,
        F> : std::true_type
    {
    };

    template <typename ExPolicy, typename Iter1, typename Iter2, typename F,
        typename Proj1, typename Proj2>
        requires(
            datapar_equality_applies<ExPolicy, Iter1, Iter2, F, Proj1, Proj2>())
    struct parts_call_with_packs<sequential_mismatch_binary_t<ExPolicy>, Iter1,
        Iter2, F, Proj1, Proj2> : std::true_type
    {
    };
}    // namespace hpx::parallel::detail

#endif
