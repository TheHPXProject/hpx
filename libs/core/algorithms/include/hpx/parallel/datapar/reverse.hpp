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
#include <hpx/parallel/algorithms/detail/reverse.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>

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
    // Whether reverse with the policy swaps the elements with packs: a
    // contiguous range of a type the policy's backend packs, with an
    // iterator that doesn't customize iter_swap (the element-wise loop calls
    // std::ranges::iter_swap, which would call it). These are arithmetic
    // types, whose elements no user-provided swap exchanges, so that loading
    // a pack from each end and storing each, its lanes reversed, at the
    // other end swaps the elements as std::ranges::iter_swap does.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter>
    constexpr bool datapar_reverse_applies() noexcept
    {
        if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter> &&
            !hpx::traits::has_custom_iter_swap_v<Iter, Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            using backend = traits::policy_datapar_backend_t<ExPolicy>;

            // (references to the value type itself: not const, not volatile)
            if constexpr (std::is_same_v<std::iter_reference_t<Iter>,
                              value_type&> &&
                datapar_kernel_value_type_v<value_type, backend>)
            {
                if constexpr (traits::is_vector_pack_v<traits::datapar_pack_t<
                                  datapar_kernel_packs_t<ExPolicy>,
                                  value_type>>)
                {
                    return util::detail::iterator_datapar_compatible_v<Iter,
                        backend>;
                }
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Swaps the count elements starting at first with the count elements
    // before last in mirrored order with packs: single elements up to the
    // alignment of a pack at the front, then a pack from each end, stored
    // with its lanes reversed at the other end (aligned at the front where
    // the stride keeps the packs aligned, unaligned at the back), then the
    // remaining single elements. The count elements at each end don't
    // overlap.
    HPX_CXX_CORE_EXPORT template <typename T, typename Packs>
    struct datapar_reverse_n
    {
        using V = traits::datapar_pack_t<Packs, T>;

        template <bool Aligned>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void reverse_packs(
            T* first, T* last, std::size_t packs)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            for (/* */; packs != 0; --packs)
            {
                last -= size;
                V const front = Aligned ?
                    traits::vector_pack_load<V, T>::aligned(first) :
                    traits::vector_pack_load<V, T>::unaligned(first);
                V const back = traits::vector_pack_load<V, T>::unaligned(last);
                V to_back = traits::vector_pack_reverse(front);
                V to_front = traits::vector_pack_reverse(back);
                traits::vector_pack_store<V, T>::unaligned(to_back, last);
                if constexpr (Aligned)
                {
                    traits::vector_pack_store<V, T>::aligned(to_front, first);
                }
                else
                {
                    traits::vector_pack_store<V, T>::unaligned(to_front, first);
                }
                first += size;
            }
        }

        HPX_HOST_DEVICE HPX_FORCEINLINE static void call(
            T* first, T* last, std::size_t count)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            constexpr std::size_t alignment =
                traits::vector_pack_alignment_v<V>;

            // the elements before the first aligned pack at the front (none
            // if the elements are not aligned to their size, as double may
            // be on 32-bit x86: then no pack is aligned)
            std::size_t head = 0;
            if (std::size_t const offset =
                    reinterpret_cast<std::uintptr_t>(first) % alignment;
                offset != 0 && (alignment - offset) % sizeof(T) == 0)
            {
                head = (std::min) (count, (alignment - offset) / sizeof(T));
            }
            std::swap_ranges(first, first + head, std::reverse_iterator(last));
            first += head;
            last -= head;
            count -= head;

            // (no packs: first may be where the back elements start, or null
            // for an empty range, which the alignment check mustn't read)
            if (std::size_t const packs = count / size; packs != 0)
            {
                constexpr bool stride_keeps_alignment =
                    (size * sizeof(T)) % alignment == 0;
                if (stride_keeps_alignment &&
                    util::detail::is_pack_aligned<V>(first))
                {
                    reverse_packs<true>(first, last, packs);
                }
                else
                {
                    reverse_packs<false>(first, last, packs);
                }
                first += packs * size;
                last -= packs * size;
                count -= packs * size;
            }

            std::swap_ranges(first, first + count, std::reverse_iterator(last));
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter>
        requires(datapar_reverse_applies<ExPolicy, Iter>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_reverse_n_t<ExPolicy>, Iter first, Iter last,
        std::size_t count)
    {
        // (last may be the end of the range: its address from first's)
        auto* const p = std::to_address(first);
        datapar_reverse_n<std::iter_value_t<Iter>,
            datapar_kernel_packs_t<ExPolicy>>::call(p, p + (last - first),
            count);
    }
}    // namespace hpx::parallel::detail

#endif
