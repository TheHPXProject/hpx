//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/advance_and_get_distance.hpp>
#include <hpx/parallel/algorithms/merge.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <type_traits>
#include <utility>

// The kernel needs vector_pack_min/max/reverse/swap_adjacent/blend_adjacent,
// which all backends but std::simd (HPX_HAVE_DATAPAR_STD_SIMD) provide; there
// merge merges with the scalar loop. The emulation runs each pack operation
// as a loop over the lanes, which makes the kernel slower than the scalar
// merge; it is enabled there anyway for the vectorpack policies, like the
// other datapar algorithms, so that it is tested with MSVC (see
// datapar_policy_takes_kernel_v).
#if !defined(HPX_HAVE_DATAPAR_STD_SIMD)
#define HPX_DATAPAR_MERGE_KERNEL 1
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The pack type a policy merges T in: the native pack for simd and
    // par_simd, fixed_size_simd<T, N> for (par_)fixed_size_simd<N>.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T>
    using datapar_merge_pack_t = traits::vector_pack_type_t<T,
        hpx::execution::policy_traits<std::decay_t<ExPolicy>>::num_lanes>;

    // The integer types the backend puts into packs. SVE has packs of the
    // fixed width integers only (not of char, long long, char8_t, ...), and
    // so has EVE on SVE (its stores pass the pointer to intrinsics that take
    // pointers to the fixed width integers: long long* doesn't convert to
    // the long* of std::int64_t on 64-bit Linux). Otherwise, EVE loads plain
    // char only on x86 (elsewhere its loads pass a char* to intrinsics that
    // take std::int8_t* or std::uint8_t*).
    template <typename T>
    inline constexpr bool datapar_merge_value_type_v =
#if defined(HPX_HAVE_DATAPAR_SVE) ||                                           \
    (defined(HPX_HAVE_DATAPAR_EVE) && defined(__ARM_FEATURE_SVE))
        std::is_same_v<T, std::int8_t> || std::is_same_v<T, std::uint8_t> ||
        std::is_same_v<T, std::int16_t> || std::is_same_v<T, std::uint16_t> ||
        std::is_same_v<T, std::int32_t> || std::is_same_v<T, std::uint32_t> ||
        std::is_same_v<T, std::int64_t> || std::is_same_v<T, std::uint64_t>;
#else
        std::is_integral_v<T> && !std::is_same_v<T, bool>
#if defined(HPX_HAVE_DATAPAR_EVE) &&                                           \
    !(defined(__x86_64__) || defined(_M_X64) || defined(__i386__) ||           \
        defined(_M_IX86))
        && !std::is_same_v<T, char>
#endif
        ;
#endif

    // Whether the vector kernel merges these ranges. It needs contiguous
    // ranges of elements that aren't volatile (it loads and stores whole
    // packs) and of the same integral type (equal elements are then
    // indistinguishable, so the kernel's order of equal elements from both
    // inputs, which differs from std::merge's, can't be observed; floating
    // point (-0.0 and +0.0) and projections could observe it), a comparator
    // whose order on T is known (datapar_order_v), an integer type the
    // backend puts into packs (datapar_merge_value_type_v) and a pack whose
    // number of lanes is a power of two (the bitonic network swaps groups of
    // half, a quarter, ... of the lanes). These comparators compare builtin
    // integers (std::less and std::greater can't be specialized for them), so
    // the kernel, which doesn't call them for each pair of elements, gives
    // the same result as the scalar merge.
    //
    // The vectorpack policies (simd, par_simd, ...) merge with the pack they
    // name. As the result can't differ from the scalar merge, the other
    // policies (seq, par, ...) take the kernel as well, with the native pack,
    // where datapar_policy_takes_kernel_v allows it.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename OutIter, typename Comp, typename Proj1,
        typename Proj2>
    constexpr bool datapar_merge_applies() noexcept
    {
#if defined(HPX_DATAPAR_MERGE_KERNEL)
        if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter1> &&
            hpx::traits::is_contiguous_iterator_v<Iter2> &&
            hpx::traits::is_contiguous_iterator_v<OutIter> &&
            !std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<Iter1>>> &&
            !std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<Iter2>>> &&
            !std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<OutIter>>>)
        {
            using T = std::iter_value_t<Iter1>;
            if constexpr (std::is_same_v<T, std::iter_value_t<Iter2>> &&
                std::is_same_v<T, std::iter_value_t<OutIter>> &&
                datapar_merge_value_type_v<T> &&
                datapar_order_v<Comp, T> != datapar_order::none &&
                datapar_identity_v<Proj1> && datapar_identity_v<Proj2>)
            {
                // the lanes the policy names (0 for the native pack) are
                // checked first: some backends have no packs of other widths
                // (EVE), or round them up (SVE)
                constexpr std::size_t lanes = hpx::execution::policy_traits<
                    std::decay_t<ExPolicy>>::num_lanes;
                if constexpr (lanes == 0 || std::has_single_bit(lanes))
                {
                    using V = datapar_merge_pack_t<ExPolicy, T>;
                    if constexpr (traits::is_vector_pack_v<V>)
                    {
                        return std::has_single_bit(
                            traits::vector_pack_size_v<V>);
                    }
                }
            }
        }
#endif
        return false;
    }

#if defined(HPX_DATAPAR_MERGE_KERNEL)
    ///////////////////////////////////////////////////////////////////////////
    // Merge of two sorted ranges of integers with packs V: one pack is loaded
    // from each input and the two are merged with a bitonic network (lane-wise
    // min and max, then sorting each half); the lower pack is written, the
    // upper one kept, and the next pack is loaded from the input whose next
    // element comes first. The elements left when one input has less than a
    // pack go through the scalar merge.
    HPX_CXX_CORE_EXPORT template <typename V, bool Descending>
    struct datapar_merge_kernel
    {
        using value_type = typename V::value_type;
        static constexpr std::size_t size = traits::vector_pack_size_v<V>;

        // lane-wise first and second in the merge order
        static V first_of(V lhs, V rhs) noexcept
        {
            if constexpr (Descending)
                return traits::vector_pack_max(lhs, rhs);
            else
                return traits::vector_pack_min(lhs, rhs);
        }

        static V second_of(V lhs, V rhs) noexcept
        {
            if constexpr (Descending)
                return traits::vector_pack_min(lhs, rhs);
            else
                return traits::vector_pack_max(lhs, rhs);
        }

        // the comparator: the merge applies to comparators with a known order
        // on builtin integers only, which these give as well
        using order_type =
            std::conditional_t<Descending, std::greater<>, std::less<>>;

        // sort a bitonic pack: the stages of distance Distance, Distance / 2,
        // ..., 1 compare lane i with lane i ^ distance (the groups of Distance
        // lanes swapped), the lanes whose index has the bit Distance set take
        // the second of the two
        template <std::size_t Distance>
        static V sort_bitonic(V v) noexcept
        {
            if constexpr (Distance == 0)
            {
                return v;
            }
            else
            {
                V const partner =
                    traits::vector_pack_swap_adjacent<Distance>(v);
                return sort_bitonic<Distance / 2>(
                    traits::vector_pack_blend_adjacent<Distance>(
                        first_of(v, partner), second_of(v, partner)));
            }
        }

        static value_type* call(value_type const* first1,
            value_type const* last1, value_type const* first2,
            value_type const* last2, value_type* dest)
        {
            order_type comp;
            if (last1 - first1 < static_cast<std::ptrdiff_t>(size) ||
                last2 - first2 < static_cast<std::ptrdiff_t>(size))
            {
                return sequential_merge(first1, last1, first2, last2, dest,
                    comp, hpx::identity_v, hpx::identity_v)
                    .out;
            }

            V keep = traits::vector_pack_load<V, value_type>::unaligned(first1);
            V next = traits::vector_pack_load<V, value_type>::unaligned(first2);
            first1 += size;
            first2 += size;
            while (true)
            {
                // keep is sorted, next is sorted: reversed, next makes the
                // two a bitonic sequence
                V const reversed = traits::vector_pack_reverse(next);
                V lower = sort_bitonic<size / 2>(first_of(keep, reversed));
                keep = sort_bitonic<size / 2>(second_of(keep, reversed));
                traits::vector_pack_store<V, value_type>::unaligned(
                    lower, dest);
                dest += size;

                if (last1 - first1 < static_cast<std::ptrdiff_t>(size) ||
                    last2 - first2 < static_cast<std::ptrdiff_t>(size))
                {
                    break;
                }
                bool const take2 = comp(*first2, *first1);
                value_type const* source = take2 ? first2 : first1;
                next =
                    traits::vector_pack_load<V, value_type>::unaligned(source);
                (take2 ? first2 : first1) += size;
            }

            // merge the kept pack with the rest of the input that has less
            // than a pack left, then the result with the rest of the other
            value_type kept[size];
            value_type* kept_ptr = kept;
            traits::vector_pack_store<V, value_type>::unaligned(keep, kept_ptr);

            value_type buffer[2 * size];
            if (last1 - first1 < static_cast<std::ptrdiff_t>(size))
            {
                value_type* end = sequential_merge(kept, kept + size, first1,
                    last1, buffer, comp, hpx::identity_v, hpx::identity_v)
                                      .out;
                return sequential_merge(static_cast<value_type const*>(buffer),
                    static_cast<value_type const*>(end), first2, last2, dest,
                    comp, hpx::identity_v, hpx::identity_v)
                    .out;
            }
            value_type* end = sequential_merge(kept, kept + size, first2, last2,
                buffer, comp, hpx::identity_v, hpx::identity_v)
                                  .out;
            return sequential_merge(first1, last1,
                static_cast<value_type const*>(buffer),
                static_cast<value_type const*>(end), dest, comp,
                hpx::identity_v, hpx::identity_v)
                .out;
        }
    };
#endif

    ///////////////////////////////////////////////////////////////////////////
    // The kernel handles a pack of output elements in a step of the size of
    // a comparison (see parallel_merge), for the policies the overload of
    // sequential_merge_t below takes it with.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2, typename OutIter, typename Comp, typename Proj1,
        typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_merge_applies<ExPolicy, Iter1, Iter2, OutIter, Comp, Proj1,
                Proj2>())
    constexpr std::size_t hpx_invoke(merge_elements_per_step_t<ExPolicy>,
        std::type_identity<Iter1>, std::type_identity<Iter2>,
        std::type_identity<OutIter>, std::type_identity<Comp>,
        std::type_identity<Proj1>, std::type_identity<Proj2>) noexcept
    {
        if constexpr (datapar_merge_applies<ExPolicy, Iter1, Iter2, OutIter,
                          Comp, Proj1, Proj2>())
        {
            return traits::vector_pack_size_v<
                datapar_merge_pack_t<ExPolicy, std::iter_value_t<Iter1>>>;
        }
        else
        {
            return 1;
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Chosen for all policies whose merge datapar_merge_applies accepts; the
    // other merges keep sequential_merge_t's default.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Sent1, typename Iter2, typename Sent2, typename OutIter,
        typename Comp, typename Proj1, typename Proj2>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_merge_applies<ExPolicy, Iter1, Iter2, OutIter, Comp, Proj1,
                Proj2>())
    constexpr util::in_in_out_result<Iter1, Iter2, OutIter> hpx_invoke(
        sequential_merge_t<ExPolicy>, Iter1 first1, Sent1 last1, Iter2 first2,
        Sent2 last2, OutIter dest, Comp&& comp, Proj1&& proj1, Proj2&& proj2)
    {
#if defined(HPX_DATAPAR_MERGE_KERNEL)
        if constexpr (datapar_merge_applies<ExPolicy, Iter1, Iter2, OutIter,
                          Comp, Proj1, Proj2>())
        {
            using T = std::iter_value_t<Iter1>;
            using kernel =
                datapar_merge_kernel<datapar_merge_pack_t<ExPolicy, T>,
                    datapar_order_v<Comp, T> == datapar_order::descending>;

            auto end1 = first1;
            auto const len1 = detail::advance_and_get_distance(end1, last1);
            auto end2 = first2;
            auto const len2 = detail::advance_and_get_distance(end2, last2);

            T const* const begin1 = hpx::util::get_unwrapped(first1);
            T const* const begin2 = hpx::util::get_unwrapped(first2);
            kernel::call(begin1, begin1 + len1, begin2, begin2 + len2,
                hpx::util::get_unwrapped(dest));

            return {end1, end2, std::next(dest, len1 + len2)};
        }
        else
#endif
        {
            return sequential_merge(first1, last1, first2, last2, dest,
                HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj1, proj1),
                HPX_FORWARD(Proj2, proj2));
        }
    }
}    // namespace hpx::parallel::detail

#undef HPX_DATAPAR_MERGE_KERNEL

#endif
