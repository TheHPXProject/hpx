//  Copyright (c) 2022 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/equal.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/datapar/handle_local_exceptions.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>
#include <hpx/parallel/util/result_types.hpp>
#include <hpx/parallel/util/zip_iterator.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_equal
    {
        template <typename ZipIterator, typename Token, typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void call(
            ZipIterator it, std::size_t part_count, Token& tok, F&& f)
        {
            if (tok.was_cancelled())
                return;

            // stops at the first mismatch
            if (util::const_loop_find_n<ExPolicy>(it, part_count,
                    datapar_zip_differs{f, hpx::identity_v, hpx::identity_v}) !=
                part_count)
            {
                tok.cancel();
            }
        }

        template <typename InIter1, typename InIter2, typename F>
        HPX_HOST_DEVICE HPX_FORCEINLINE static bool call(
            InIter1 first1, InIter1 last1, InIter2 first2, F&& f)
        {
            auto count = hpx::parallel::detail::distance(first1, last1);
            util::cancellation_token<> tok;
            call(hpx::util::zip_iterator(first1, first2), count, tok,
                HPX_FORWARD(F, f));
            return !tok.was_cancelled();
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
        sequential_equal_t<ExPolicy>, ZipIterator it, std::size_t part_count,
        Token& tok, F&& f)
    {
        if constexpr (datapar_zip_predicate_applies<ExPolicy, ZipIterator, F>())
        {
            return datapar_equal<datapar_kernel_policy_t<ExPolicy>>::call(it,
                part_count, tok,
                datapar_zip_predicate_of<ZipIterator>(HPX_FORWARD(F, f)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_equal<base_policy_type>(
                it, part_count, tok, HPX_FORWARD(F, f));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1,
        typename InIter2, typename F>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies<ExPolicy, InIter1, InIter2, F>())
    HPX_HOST_DEVICE HPX_FORCEINLINE bool hpx_invoke(
        sequential_equal_t<ExPolicy>, InIter1 first1, InIter1 last1,
        InIter2 first2, F&& f)
    {
        using zip_iterator = hpx::util::zip_iterator<InIter1, InIter2>;
        if constexpr (datapar_zip_predicate_applies<ExPolicy, zip_iterator,
                          F>())
        {
            return datapar_equal<datapar_kernel_policy_t<ExPolicy>>::call(
                first1, last1, first2,
                datapar_zip_predicate_of<zip_iterator>(HPX_FORWARD(F, f)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_equal<base_policy_type>(
                first1, last1, first2, HPX_FORWARD(F, f));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_equal_binary
    {
        template <typename ZipIterator, typename Token, typename F,
            typename Proj1, typename Proj2>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void call(ZipIterator it,
            std::size_t part_count, Token& tok, F&& f, Proj1&& proj1,
            Proj2&& proj2)
        {
            if (tok.was_cancelled())
                return;

            // stops at the first mismatch
            if (util::const_loop_find_n<ExPolicy>(it, part_count,
                    datapar_zip_differs{f, proj1, proj2}) != part_count)
            {
                tok.cancel();
            }
        }

        template <typename InIter1, typename Sent1, typename InIter2,
            typename Sent2, typename F, typename Proj1, typename Proj2>
        HPX_HOST_DEVICE HPX_FORCEINLINE static bool call(InIter1 first1,
            Sent1 last1, InIter2 first2, Sent2 last2, F&& f, Proj1&& proj1,
            Proj2&& proj2)
        {
            // ranges of different lengths are never equal, and the predicate
            // is not called (as for the sequential algorithm)
            auto const count = hpx::parallel::detail::distance(first1, last1);
            if (count != hpx::parallel::detail::distance(first2, last2))
            {
                return false;
            }

            util::cancellation_token<> tok;
            call(hpx::util::zip_iterator(first1, first2), count, tok,
                HPX_FORWARD(F, f), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));
            return !tok.was_cancelled();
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
        sequential_equal_binary_t<ExPolicy>, ZipIterator it,
        std::size_t part_count, Token& tok, F&& f, Proj1&& proj1, Proj2&& proj2)
    {
        if constexpr (datapar_zip_predicate_applies<ExPolicy, ZipIterator, F,
                          Proj1, Proj2>())
        {
            return datapar_equal_binary<
                datapar_kernel_policy_t<ExPolicy>>::call(it, part_count, tok,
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
            return sequential_equal_binary<base_policy_type>(it, part_count,
                tok, HPX_FORWARD(F, f), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1,
        typename Sent1, typename InIter2, typename Sent2, typename F,
        typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (std::sized_sentinel_for<Sent1, InIter1> &&
                std::sized_sentinel_for<Sent2, InIter2> &&
                datapar_equality_applies<ExPolicy, InIter1, InIter2, F, Proj1,
                    Proj2>()))
    HPX_HOST_DEVICE HPX_FORCEINLINE bool hpx_invoke(
        sequential_equal_binary_t<ExPolicy>, InIter1 first1, Sent1 last1,
        InIter2 first2, Sent2 last2, F&& f, Proj1&& proj1, Proj2&& proj2)
    {
        using zip_iterator = hpx::util::zip_iterator<InIter1, InIter2>;
        if constexpr (datapar_zip_predicate_applies<ExPolicy, zip_iterator, F,
                          Proj1, Proj2>())
        {
            return datapar_equal_binary<
                datapar_kernel_policy_t<ExPolicy>>::call(first1, last1, first2,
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
            return sequential_equal_binary<base_policy_type>(first1, last1,
                first2, last2, HPX_FORWARD(F, f), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));
        }
    }

    // (see parts_call_with_packs)
    template <typename ExPolicy, typename Iter1, typename Iter2, typename F>
        requires(datapar_equality_applies<ExPolicy, Iter1, Iter2, F>())
    struct parts_call_with_packs<sequential_equal_t<ExPolicy>, Iter1, Iter2, F>
      : std::true_type
    {
    };

    template <typename ExPolicy, typename Iter1, typename Iter2, typename F,
        typename Proj1, typename Proj2>
        requires(
            datapar_equality_applies<ExPolicy, Iter1, Iter2, F, Proj1, Proj2>())
    struct parts_call_with_packs<sequential_equal_binary_t<ExPolicy>, Iter1,
        Iter2, F, Proj1, Proj2> : std::true_type
    {
    };
}    // namespace hpx::parallel::detail

#endif
