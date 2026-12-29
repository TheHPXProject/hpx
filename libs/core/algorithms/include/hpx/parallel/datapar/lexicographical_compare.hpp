//  Copyright (c) 2026 Mohammad Izaan
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/lexicographical_compare.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>
#include <hpx/parallel/util/loop.hpp>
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
    // Whether pred holds for the elements (or packs) of two zipped ranges in
    // one of both orders, each after its projection (a type of its own to be
    // inlined always, see datapar_zip_differs).
    HPX_CXX_CORE_EXPORT template <typename Pred, typename Proj1, typename Proj2>
    struct datapar_zip_decides
    {
        Pred& pred;
        Proj1& proj1;
        Proj2& proj2;

        template <typename Tuple>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr auto operator()(
            Tuple const& t) const
        {
            auto const& a = HPX_INVOKE(proj1, hpx::get<0>(t));
            auto const& b = HPX_INVOKE(proj2, hpx::get<1>(t));
            return HPX_INVOKE(pred, a, b) || HPX_INVOKE(pred, b, a);
        }
    };

    template <typename Pred, typename Proj1, typename Proj2>
    datapar_zip_decides(Pred&, Proj1&, Proj2&)
        -> datapar_zip_decides<Pred, Proj1, Proj2>;

    ///////////////////////////////////////////////////////////////////////////
    // The kernel compares the elements of both ranges in both orders,
    // pred(a, b) and pred(b, a), and stops at the first position where one of
    // them holds: the scalar loop decides there. It asks each pack only
    // whether a lane decides and looks up the position once, after the loop
    // (util::const_loop_find_n).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_lexicographical_compare
    {
        // The elements a part compares between two checks of the token (a
        // multiple of the number of lanes of all packs).
        static constexpr std::size_t block_size = 256;

        // the part of the parallel algorithm: cancels tok at the first
        // position that decides, stops where an earlier part cancelled it
        // (checked before each block of block_size elements)
        template <typename ZipIterator, typename Token, typename Pred,
            typename Proj1, typename Proj2>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void call(std::size_t base_idx,
            ZipIterator it, std::size_t part_count, Token& tok, Pred&& pred,
            Proj1&& proj1, Proj2&& proj2)
        {
            datapar_zip_decides const decides{pred, proj1, proj2};

            for (std::size_t done = 0; done != part_count; /* */)
            {
                if (tok.was_cancelled(base_idx + done))
                    return;

                std::size_t const count =
                    (std::min) (block_size, part_count - done);
                std::size_t const pos =
                    util::const_loop_find_n<ExPolicy>(it, count, decides);
                if (pos != count)
                {
                    tok.cancel(base_idx + done + pos);
                    return;
                }

                std::advance(it, count);
                done += count;
            }
        }

        template <typename InIter1, typename Sent1, typename InIter2,
            typename Sent2, typename Pred, typename Proj1, typename Proj2>
        HPX_HOST_DEVICE HPX_FORCEINLINE static bool call(InIter1 first1,
            Sent1 last1, InIter2 first2, Sent2 last2, Pred&& pred,
            Proj1&& proj1, Proj2&& proj2)
        {
            auto const count1 = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first1, last1));
            auto const count2 = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first2, last2));
            std::size_t const count = (std::min) (count1, count2);

            std::size_t const pos = util::const_loop_find_n<ExPolicy>(
                hpx::util::zip_iterator(first1, first2), count,
                datapar_zip_decides{pred, proj1, proj2});
            if (pos != count)
            {
                std::advance(first1, pos);
                std::advance(first2, pos);
                return HPX_INVOKE(pred, HPX_INVOKE(proj1, *first1),
                    HPX_INVOKE(proj2, *first2));
            }

            // one range is a prefix of the other
            return count1 < count2;
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Whether Pred, called with the results of Proj1 and Proj2 for packs of
    // types V1 and V2, is declared to return a type that converts to bool.
    template <typename Pred, typename Proj1, typename Proj2, typename V1,
        typename V2>
    concept datapar_bool_predicate = requires(Pred& pred,
        datapar_kernel_projection_t<Proj1>& proj1,
        datapar_kernel_projection_t<Proj2>& proj2, V1 const& a, V2 const& b) {
        requires std::is_convertible_v<decltype(HPX_INVOKE(pred,
                                           HPX_INVOKE(proj1, a),
                                           HPX_INVOKE(proj2, b))),
            bool>;
    };

    // Whether pred (after proj1 and proj2) can be called with the packs of
    // ZipIterator in both orders, giving masks, and with the packs of one
    // lane the kernel passes the single elements as. Packs are the packs of
    // the policy the kernel runs with.
    template <typename ZipIterator, typename Pred, typename Proj1,
        typename Proj2, typename Packs = traits::datapar_packs<>>
    struct datapar_lexicographical_compare_predicate : std::false_type
    {
    };

    template <typename Iter1, typename Iter2, typename Pred, typename Proj1,
        typename Proj2, typename Packs>
    struct datapar_lexicographical_compare_predicate<
        hpx::util::zip_iterator<Iter1, Iter2>, Pred, Proj1, Proj2, Packs>
    {
        using V1 = traits::datapar_pack_t<Packs, std::iter_value_t<Iter1>>;
        using V2 = traits::datapar_pack_t<Packs, std::iter_value_t<Iter2>>;
        using S1 = traits::datapar_pack_t<Packs, std::iter_value_t<Iter1>, 1>;
        using S2 = traits::datapar_pack_t<Packs, std::iter_value_t<Iter2>, 1>;

        // (a predicate declared to return a type that converts to bool
        // compares single elements, even if its declaration accepts packs)
        static constexpr bool value =
            !datapar_bool_predicate<Pred, Proj1, Proj2, V1, V2> &&
            datapar_pack_predicate<Pred, Proj1, Proj2, V1, V2> &&
            datapar_pack_predicate<Pred, Proj2, Proj1, V2, V1> &&
            datapar_lane_predicate<Pred, Proj1, Proj2, S1, S2> &&
            datapar_lane_predicate<Pred, Proj2, Proj1, S2, S1>;
    };

    // Whether the kernel runs for a call with a vectorpack policy on the
    // ranges ZipIterator zips: comparators known to order the (same) value
    // type with < or > and identity projections (datapar_order_ranges),
    // compared with hpx::parallel::detail::less or greater, and predicates
    // that accept the packs of the policy (Packs, see above).
    HPX_CXX_CORE_EXPORT template <typename ZipIterator, typename Pred,
        typename Proj1, typename Proj2,
        typename Packs = traits::datapar_packs<>>
    struct datapar_lexicographical_compare_applies : std::false_type
    {
    };

    template <typename Iter1, typename Iter2, typename Pred, typename Proj1,
        typename Proj2, typename Packs>
    struct datapar_lexicographical_compare_applies<
        hpx::util::zip_iterator<Iter1, Iter2>, Pred, Proj1, Proj2, Packs>
    {
        static constexpr bool known =
            datapar_order_ranges<typename Packs::backend, Iter1, Iter2, Pred,
                Proj1, Proj2>();

        static constexpr bool compute() noexcept
        {
            if constexpr (known)
            {
                return true;
            }
            // (nested, the packs are named only for datapar compatible
            // ranges)
            else if constexpr (util::detail::iterator_datapar_compatible_v<
                                   hpx::util::zip_iterator<Iter1, Iter2>,
                                   typename Packs::backend>)
            {
                return datapar_lexicographical_compare_predicate<
                    hpx::util::zip_iterator<Iter1, Iter2>, Pred, Proj1, Proj2,
                    Packs>::value;
            }
            else
            {
                return false;
            }
        }

        static constexpr bool value = compute();
    };

    // The comparator to run the kernel with (see above).
    template <typename ZipIterator, typename Proj1, typename Proj2,
        typename Packs, typename Pred>
    constexpr decltype(auto) datapar_lexicographical_compare_predicate_of(
        Pred&& pred) noexcept
    {
        using applies =
            datapar_lexicographical_compare_applies<std::decay_t<ZipIterator>,
                std::decay_t<Pred>, std::decay_t<Proj1>, std::decay_t<Proj2>,
                Packs>;
        if constexpr (applies::known)
        {
            using T = std::iter_value_t<typename hpx::tuple_element<0,
                typename std::decay_t<ZipIterator>::iterator_tuple_type>::type>;
            return datapar_order_comparator_of<T>(HPX_FORWARD(Pred, pred));
        }
        else
        {
            return HPX_FORWARD(Pred, pred);
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The vectorpack policies run the kernel where
    // datapar_lexicographical_compare_applies allows it. The other policies
    // run it with to_simd(policy) where datapar_order_applies2 accepts the
    // call, comparing with hpx::parallel::detail::less or greater instead of
    // calling the comparator (see datapar/known_operations.hpp), for ranges
    // whose sizes the kernel gets without walking them (it measures both
    // first, where the scalar loop may stop at the first element).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter1,
        typename Sent1, typename InIter2, typename Sent2, typename Pred,
        typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (datapar_order_applies2<ExPolicy, InIter1, InIter2, Pred, Proj1,
                 Proj2>() &&
                std::sized_sentinel_for<Sent1, InIter1> &&
                std::sized_sentinel_for<Sent2, InIter2>) )
    HPX_HOST_DEVICE HPX_FORCEINLINE bool hpx_invoke(
        sequential_lexicographical_compare_t<ExPolicy>, InIter1 first1,
        Sent1 last1, InIter2 first2, Sent2 last2, Pred&& pred, Proj1&& proj1,
        Proj2&& proj2)
    {
        using zip_iterator = hpx::util::zip_iterator<InIter1, InIter2>;
        using packs = datapar_kernel_packs_t<ExPolicy>;
        if constexpr (datapar_lexicographical_compare_applies<zip_iterator,
                          std::decay_t<Pred>, std::decay_t<Proj1>,
                          std::decay_t<Proj2>, packs>::value)
        {
            return datapar_lexicographical_compare<
                datapar_kernel_policy_t<ExPolicy>>::call(first1, last1, first2,
                last2,
                datapar_lexicographical_compare_predicate_of<zip_iterator,
                    Proj1, Proj2, packs>(HPX_FORWARD(Pred, pred)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_lexicographical_compare<base_policy_type>(first1,
                last1, first2, last2, HPX_FORWARD(Pred, pred),
                HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename ZipIterator,
        typename Token, typename Pred, typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_order_applies_zip_v<ExPolicy, ZipIterator, Pred, Proj1,
                Proj2>)
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_lexicographical_compare_t<ExPolicy>, std::size_t base_idx,
        ZipIterator it, std::size_t part_count, Token& tok, Pred&& pred,
        Proj1&& proj1, Proj2&& proj2)
    {
        using packs = datapar_kernel_packs_t<ExPolicy>;
        if constexpr (datapar_lexicographical_compare_applies<
                          std::decay_t<ZipIterator>, std::decay_t<Pred>,
                          std::decay_t<Proj1>, std::decay_t<Proj2>,
                          packs>::value)
        {
            return datapar_lexicographical_compare<
                datapar_kernel_policy_t<ExPolicy>>::call(base_idx, it,
                part_count, tok,
                datapar_lexicographical_compare_predicate_of<ZipIterator, Proj1,
                    Proj2, packs>(HPX_FORWARD(Pred, pred)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_lexicographical_compare<base_policy_type>(
                base_idx, it, part_count, tok, HPX_FORWARD(Pred, pred),
                HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
        }
    }
}    // namespace hpx::parallel::detail

#endif
