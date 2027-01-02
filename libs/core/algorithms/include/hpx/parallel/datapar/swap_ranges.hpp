//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/swap_ranges.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <iterator>
#include <memory>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Whether swap_ranges with the policy swaps the ranges with packs:
    // contiguous ranges of the same type, which the policy's backend packs,
    // with iterators that don't customize iter_swap (the element-wise loop
    // calls std::ranges::iter_swap, which would call it). These are
    // arithmetic types, whose elements no user-provided swap exchanges, so
    // that loading both packs and storing each into the other range swaps
    // the elements as std::ranges::iter_swap does.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2>
    constexpr bool datapar_swap_ranges_applies() noexcept
    {
        if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter1> &&
            hpx::traits::is_contiguous_iterator_v<Iter2> &&
            !hpx::traits::has_custom_iter_swap_v<Iter1, Iter2>)
        {
            using value_type = std::iter_value_t<Iter1>;
            using backend = traits::policy_datapar_backend_t<ExPolicy>;

            // (references to the value type itself: not const, not volatile)
            if constexpr (std::is_same_v<value_type,
                              std::iter_value_t<Iter2>> &&
                std::is_same_v<std::iter_reference_t<Iter1>, value_type&> &&
                std::is_same_v<std::iter_reference_t<Iter2>, value_type&> &&
                datapar_kernel_value_type_v<value_type, backend>)
            {
                if constexpr (traits::is_vector_pack_v<traits::datapar_pack_t<
                                  datapar_kernel_packs_t<ExPolicy>,
                                  value_type>>)
                {
                    return util::detail::iterator_datapar_compatible_v<Iter1,
                               backend> &&
                        util::detail::iterator_datapar_compatible_v<Iter2,
                            backend>;
                }
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Swaps count elements of two ranges with packs: single elements up to
    // the alignment of a pack in the first range, then packs (aligned in the
    // first range where the stride keeps them aligned, unaligned in the
    // second), then the remaining single elements.
    HPX_CXX_CORE_EXPORT template <typename T, typename Packs>
    struct datapar_swap_ranges_n
    {
        using V = traits::datapar_pack_t<Packs, T>;

        template <bool Aligned>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void swap_packs(
            T* first1, T* first2, std::size_t packs)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            for (/* */; packs != 0; --packs)
            {
                V pack1 = Aligned ?
                    traits::vector_pack_load<V, T>::aligned(first1) :
                    traits::vector_pack_load<V, T>::unaligned(first1);
                V pack2 = traits::vector_pack_load<V, T>::unaligned(first2);
                traits::vector_pack_store<V, T>::unaligned(pack1, first2);
                if constexpr (Aligned)
                {
                    traits::vector_pack_store<V, T>::aligned(pack2, first1);
                }
                else
                {
                    traits::vector_pack_store<V, T>::unaligned(pack2, first1);
                }
                first1 += size;
                first2 += size;
            }
        }

        HPX_HOST_DEVICE HPX_FORCEINLINE static void call(
            T* first1, T* first2, std::size_t count)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            constexpr std::size_t alignment =
                traits::vector_pack_alignment_v<V>;

            // the elements before the first aligned pack of the first range
            // (none if the elements are not aligned to their size, as double
            // may be on 32-bit x86: then no pack is aligned)
            std::size_t head = 0;
            if (std::size_t const offset =
                    reinterpret_cast<std::uintptr_t>(first1) % alignment;
                offset != 0 && (alignment - offset) % sizeof(T) == 0)
            {
                head = (std::min) (count, (alignment - offset) / sizeof(T));
            }
            first2 = std::swap_ranges(first1, first1 + head, first2);
            first1 += head;
            count -= head;

            // (no packs: first1 may be the end of the range, or null for an
            // empty one, which the alignment check mustn't read)
            if (std::size_t const packs = count / size; packs != 0)
            {
                constexpr bool stride_keeps_alignment =
                    (size * sizeof(T)) % alignment == 0;
                if (stride_keeps_alignment &&
                    util::detail::is_pack_aligned<V>(first1))
                {
                    swap_packs<true>(first1, first2, packs);
                }
                else
                {
                    swap_packs<false>(first1, first2, packs);
                }
                first1 += packs * size;
                first2 += packs * size;
                count -= packs * size;
            }

            std::swap_ranges(first1, first1 + count, first2);
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter1,
        typename Iter2>
        requires(datapar_swap_ranges_applies<ExPolicy, Iter1, Iter2>())
    HPX_HOST_DEVICE HPX_FORCEINLINE util::in_in_result<Iter1, Iter2> hpx_invoke(
        sequential_swap_ranges_n_t<ExPolicy>, Iter1 first1, Iter2 first2,
        std::size_t count)
    {
        datapar_swap_ranges_n<std::iter_value_t<Iter1>,
            datapar_kernel_packs_t<ExPolicy>>::call(std::to_address(first1),
            std::to_address(first2), count);

        using difference_type1 = std::iter_difference_t<Iter1>;
        using difference_type2 = std::iter_difference_t<Iter2>;
        return {std::next(first1, static_cast<difference_type1>(count)),
            std::next(first2, static_cast<difference_type2>(count))};
    }
}    // namespace hpx::parallel::detail

#endif
