//  Copyright (c) 2026 Arivoli Ramamoorthy
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_to_sentinel.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/search.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>
#include <hpx/parallel/datapar/find.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/zip_iterator.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // search compares positions of the range with the second range as
    // find_end does, from the front: datapar_find_end_kernel::first_match,
    // under the conditions of find_end (datapar_find_end_kernel_applies).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename Pred, typename Proj1, typename Proj2>
    constexpr bool datapar_search_applies() noexcept
    {
        return datapar_find_end_kernel_applies<ExPolicy, Iter1, Iter2, Pred,
            Proj1, Proj2>();
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_search
    {
        template <typename Iter1, typename Iter2, typename Stop, typename Pred,
            typename Proj1, typename Proj2>
        [[nodiscard]] static std::size_t position(Iter1 first,
            std::size_t const candidates, Iter2 needle, std::size_t const n,
            Stop&& stop, Pred& op, Proj1& proj1, Proj2& proj2)
        {
            using kernel_type =
                datapar_find_end_kernel<std::iter_value_t<Iter1>,
                    std::iter_value_t<Iter2>, std::decay_t<ExPolicy>>;
            return kernel_type::first_match(hpx::util::get_unwrapped(first),
                candidates, hpx::util::get_unwrapped(needle), n, stop, op,
                proj1, proj2);
        }

        template <typename Iter1, typename Sent1, typename Iter2,
            typename Sent2, typename Pred, typename Proj1, typename Proj2>
        static Iter1 call(Iter1 first1, Sent1 last1, Iter2 first2, Sent2 last2,
            Pred&& op, Proj1&& proj1, Proj2&& proj2)
        {
            auto const count = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first1, last1));
            auto const diff = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first2, last2));

            // an empty sequence is found at the start, a too long one not
            if (diff == 0)
            {
                return first1;
            }
            if (diff > count)
            {
                return detail::advance_to_sentinel(first1, last1);
            }

            std::size_t const candidates = count - diff + 1;
            std::size_t const pos = position(
                first1, candidates, first2, diff,
                [](std::size_t) noexcept { return false; }, op, proj1, proj2);
            if (pos == candidates)
            {
                return detail::advance_to_sentinel(first1, last1);
            }
            return std::next(first1, static_cast<std::ptrdiff_t>(pos));
        }

        // A part of a partitioned search: it searches its positions from the
        // front, stops once a part before it has found a match, and records
        // the position of its own first match.
        template <typename Iter1, typename Iter2, typename Token, typename Pred,
            typename Proj1, typename Proj2>
        static void call(Iter1 it, Iter2 s_first, std::size_t const base_idx,
            std::size_t const part_size, std::size_t const diff, Token& tok,
            Pred&& op, Proj1&& proj1, Proj2&& proj2)
        {
            if (diff == 0 || part_size == 0)
            {
                return;
            }

            using data_type = decltype(tok.get_data());
            std::size_t const pos = position(
                it, part_size, s_first, diff,
                [&tok, base_idx](std::size_t const lowest) {
                    return tok.was_cancelled(
                        static_cast<data_type>(base_idx + lowest));
                },
                op, proj1, proj2);
            if (pos != part_size)
            {
                tok.cancel(static_cast<data_type>(base_idx + pos));
            }
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // search_n under the vectorpack policies: the predicate, called with a
    // projected pack and the projected value, must return a mask.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename V,
        typename Pred, typename Proj>
    constexpr bool search_n_datapar_compatible() noexcept
    {
        if constexpr (!hpx::traits::is_contiguous_iterator_v<Iter> ||
            !hpx::parallel::util::detail::iterator_datapar_compatible_v<Iter,
                traits::policy_datapar_backend_t<ExPolicy>>)
        {
            return false;
        }
        else
        {
            using value_type = typename std::iterator_traits<Iter>::value_type;
            using pack_type =
                traits::datapar_pack_t<datapar_native_packs_t<ExPolicy>,
                    value_type>;

            return requires(pack_type& pack, Pred& predicate, Proj& pack_proj,
                V const& value) {
                requires !std::is_arithmetic_v<std::decay_t<decltype(HPX_INVOKE(
                    predicate, HPX_INVOKE(pack_proj, pack), value))>>;
                hpx::parallel::traits::any_of(
                    HPX_INVOKE(predicate, HPX_INVOKE(pack_proj, pack), value));
            };
        }
    }

    // Whether search_n called with one of the other policies compares packs
    // with the value instead (with the vectorpack kernel and
    // hpx::parallel::detail::equal_to): the conditions of find for the range
    // and the value, and a predicate known to compare with ==.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename V,
        typename Pred, typename Proj>
    constexpr bool datapar_search_n_applies() noexcept
    {
        if constexpr (datapar_find_applies<ExPolicy, Iter, V, Proj>())
        {
            return datapar_equality_v<Pred, std::iter_value_t<Iter>>;
        }
        else
        {
            return false;
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The vectorpack policies take datapar_search where the iterators and the
    // predicate allow it (datapar_zip_predicate_applies); the other policies
    // where datapar_equality_applies accepts the call (see
    // datapar/known_operations.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Sent1, typename Iter2, typename Sent2, typename Pred,
        typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies<ExPolicy, Iter1, Iter2, Pred, Proj1,
                Proj2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter1 hpx_invoke(
        sequential_search_t<ExPolicy>, Iter1 first, Sent1 last, Iter2 s_first,
        Sent2 s_last, Pred&& op, Proj1&& proj1, Proj2&& proj2)
    {
        if constexpr (datapar_search_applies<ExPolicy, Iter1, Iter2, Pred,
                          Proj1, Proj2>())
        {
            using zip_iterator = hpx::util::zip_iterator<Iter1, Iter2>;
            return datapar_search<datapar_kernel_policy_t<ExPolicy>>::call(
                first, last, s_first, s_last,
                datapar_zip_predicate_of<zip_iterator, Proj1, Proj2>(
                    HPX_FORWARD(Pred, op)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_search_t<base_policy_type>{}(first, last, s_first,
                s_last, HPX_FORWARD(Pred, op), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename Token, typename Pred, typename Proj1,
        typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_equality_applies<ExPolicy, Iter1, Iter2, Pred, Proj1,
                Proj2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_search_t<ExPolicy>, Iter1 it, Iter2 s_first,
        std::size_t base_idx, std::size_t part_size, std::size_t diff,
        std::size_t count, Token& tok, Pred&& op, Proj1&& proj1, Proj2&& proj2)
    {
        if constexpr (datapar_search_applies<ExPolicy, Iter1, Iter2, Pred,
                          Proj1, Proj2>())
        {
            using zip_iterator = hpx::util::zip_iterator<Iter1, Iter2>;
            datapar_search<datapar_kernel_policy_t<ExPolicy>>::call(it, s_first,
                base_idx, part_size, diff, tok,
                datapar_zip_predicate_of<zip_iterator, Proj1, Proj2>(
                    HPX_FORWARD(Pred, op)),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj1, proj1)),
                hpx::traits::identity_projection_for(
                    HPX_FORWARD(Proj2, proj2)));
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            sequential_search_t<base_policy_type>{}(it, s_first, base_idx,
                part_size, diff, count, tok, HPX_FORWARD(Pred, op),
                HPX_FORWARD(Proj1, proj1), HPX_FORWARD(Proj2, proj2));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Size, typename V, typename Token, typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_search_n_applies<ExPolicy, Iter, V, Pred, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_search_n_t<ExPolicy>, Iter it, std::size_t base_idx,
        std::size_t part_size, std::ptrdiff_t max_start, Size count,
        V const& value_proj, Token& tok, Pred&& pred, Proj&& proj)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            // the vectorpack kernel, comparing with the value converted to
            // the value type, as the scalar comparison does
            sequential_search_n_t<datapar_kernel_policy_t<ExPolicy>>{}(it,
                base_idx, part_size, max_start, count,
                static_cast<std::iter_value_t<Iter>>(value_proj), tok,
                hpx::parallel::detail::equal_to{}, hpx::identity{});
        }
        else if constexpr (search_n_datapar_compatible<ExPolicy, Iter, V, Pred,
                               Proj>())
        {
            using value_type = typename std::iterator_traits<Iter>::value_type;
            using pack_type =
                traits::datapar_pack_t<datapar_native_packs_t<ExPolicy>,
                    value_type>;
            constexpr std::size_t pack_size =
                hpx::parallel::traits::vector_pack_size_v<pack_type>;

            // Sliding-window scan: load pack_size elements at a time and track
            // the carry (consecutive matches before the current position).
            // The no-match fast path skips packs in O(1).
            std::ptrdiff_t carry = 0;
            Iter curr = it;

            // Elements to scan: all starting positions in this chunk plus the
            // tail needed to verify the last one.
            std::size_t const scan_count =
                part_size + static_cast<std::size_t>(count) - 1;
            std::size_t i = 0;

            // Cancellation is checked against the earliest start of the run
            // in progress, not the scan position: the scan reads up to
            // count - 1 elements past the last start, and those positions can
            // be >= max_start (which the token treats as cancelled).
            auto const run_start = [&]() {
                return static_cast<std::ptrdiff_t>(base_idx + i) - carry;
            };

            // SIMD bulk pass
            for (; i + pack_size <= scan_count; i += pack_size)
            {
                if (tok.was_cancelled(run_start()))
                    return;

                pack_type v(hpx::parallel::traits::vector_pack_load<pack_type,
                    value_type>::unaligned(curr));

                auto mask = HPX_INVOKE(pred, HPX_INVOKE(proj, v), value_proj);

                if (!hpx::parallel::traits::any_of(mask))
                {
                    // Fast path: no element in this pack matches; wipe carry.
                    carry = 0;
                    std::advance(curr, pack_size);
                    continue;
                }

                if (hpx::parallel::traits::all_of(mask))
                {
                    // Entire pack matches; extend the run.
                    std::ptrdiff_t const carry_before = carry;
                    carry += static_cast<std::ptrdiff_t>(pack_size);
                    if (carry >= static_cast<std::ptrdiff_t>(count))
                    {
                        std::ptrdiff_t const start =
                            static_cast<std::ptrdiff_t>(base_idx + i) -
                            carry_before;
                        if (start < max_start)
                            tok.cancel(start);
                        return;
                    }
                    std::advance(curr, pack_size);
                    continue;
                }

                // Mixed: process lane by lane to maintain exact carry.
                for (std::size_t j = 0; j < pack_size; ++j, ++curr)
                {
                    if (HPX_INVOKE(pred, HPX_INVOKE(proj, *curr), value_proj))
                    {
                        if (++carry >= static_cast<std::ptrdiff_t>(count))
                        {
                            std::ptrdiff_t const start =
                                static_cast<std::ptrdiff_t>(base_idx + i + j) -
                                (static_cast<std::ptrdiff_t>(count) - 1);
                            if (start < max_start)
                                tok.cancel(start);
                            return;
                        }
                    }
                    else
                    {
                        carry = 0;
                    }
                }
            }

            // Scalar tail (< pack_size elements remaining)
            for (; i < scan_count; ++i, ++curr)
            {
                if (tok.was_cancelled(run_start()))
                    return;

                if (HPX_INVOKE(pred, HPX_INVOKE(proj, *curr), value_proj))
                {
                    if (++carry >= static_cast<std::ptrdiff_t>(count))
                    {
                        std::ptrdiff_t const start =
                            static_cast<std::ptrdiff_t>(base_idx + i) -
                            (static_cast<std::ptrdiff_t>(count) - 1);
                        if (start < max_start)
                            tok.cancel(start);
                        return;
                    }
                }
                else
                {
                    carry = 0;
                }
            }
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_search_n_t<base_policy_type>{}(it, base_idx,
                part_size, max_start, count, value_proj, tok,
                HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
    }

    // The whole range runs the kernel above as a single part.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename Size, typename V, typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_search_n_applies<ExPolicy, Iter, V, Pred, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(
        sequential_search_n_t<ExPolicy>, Iter first, Sent last,
        typename std::iterator_traits<Iter>::difference_type n, Size count,
        V const& value_proj, Pred&& pred, Proj&& proj)
    {
        if constexpr (hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using difference_type =
                typename std::iterator_traits<Iter>::difference_type;
            difference_type const max_start =
                n - static_cast<difference_type>(count) + 1;

            hpx::parallel::util::cancellation_token<difference_type> tok(
                max_start);
            sequential_search_n_t<ExPolicy>{}(first, 0,
                static_cast<std::size_t>(max_start),
                static_cast<std::ptrdiff_t>(max_start), count, value_proj, tok,
                HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));

            difference_type const idx = tok.get_data();
            if (idx == max_start)
            {
                return hpx::parallel::detail::advance_to_sentinel(first, last);
            }
            std::advance(first, idx);
            return first;
        }
        else
        {
            using base_policy_type =
                decltype((hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>())));
            return sequential_search_n_t<base_policy_type>{}(first, last, n,
                count, value_proj, HPX_FORWARD(Pred, pred),
                HPX_FORWARD(Proj, proj));
        }
    }

    // (see parts_call_with_packs)
    template <typename ExPolicy, typename Iter1, typename Iter2, typename Pred,
        typename Proj1, typename Proj2>
        requires(datapar_equality_applies<ExPolicy, Iter1, Iter2, Pred, Proj1,
            Proj2>())
    struct parts_call_with_packs<sequential_search_t<ExPolicy>, Iter1, Iter2,
        Pred, Proj1, Proj2> : std::true_type
    {
    };
}    // namespace hpx::parallel::detail

#endif
