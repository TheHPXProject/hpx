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
#include <hpx/parallel/algorithms/detail/iota.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <memory>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Whether iota called with ExPolicy assigns values of type T to a range
    // of Iter with the datapar kernel and datapar_kernel_policy_t<ExPolicy>:
    // where the policy takes the kernels (datapar_policy_takes_kernel_v: the
    // vectorpack policies, and the others where the backend has fast pack
    // operations), for contiguous ranges of integral value types the backend
    // puts into packs (datapar_kernel_value_type_v) that aren't volatile, and
    // for integral values at least as wide as the elements. The element-wise
    // loop increments the value and converts it to the element type: both
    // wrap modulo 2^n for integers, so with a value at least as wide as the
    // element the kernel's lanes (the first value converted, plus the lane
    // index, in the element type) hold the same values. (A narrower value
    // wraps before the conversion, and the floating point types aren't
    // incrementable as iota requires.) The kernel computes in the unsigned
    // type of the elements, where the values wrap without overflowing.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T>
    constexpr bool datapar_iota_applies() noexcept
    {
        if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            using iota_type = std::remove_cvref_t<T>;
            if constexpr (std::is_integral_v<value_type> &&
                !std::is_same_v<value_type, bool> &&
                std::is_integral_v<iota_type> &&
                !std::is_same_v<iota_type, bool> &&
                sizeof(iota_type) >= sizeof(value_type) &&
                !std::is_volatile_v<
                    std::remove_reference_t<std::iter_reference_t<Iter>>>)
            {
                // (nested: the unsigned type is named only for integral
                // value types, the packs only for value types the backend
                // puts into packs)
                using unsigned_type = std::make_unsigned_t<value_type>;

                // the kernel stores through a pointer to unsigned_type, which
                // may access the elements only where it is their unsigned
                // counterpart (or a byte type); wchar_t, char16_t and char32_t
                // have unsigned types that are distinct types, and take the
                // element-wise loop
                constexpr bool unsigned_may_alias = sizeof(value_type) == 1 ||
                    std::is_same_v<value_type, unsigned_type> ||
                    std::is_same_v<value_type,
                        std::make_signed_t<unsigned_type>>;

                if constexpr (unsigned_may_alias &&
                    datapar_kernel_value_type_v<unsigned_type,
                        traits::policy_datapar_backend_t<ExPolicy>>)
                {
                    if constexpr (traits::is_vector_pack_v<
                                      traits::datapar_pack_t<
                                          datapar_kernel_packs_t<ExPolicy>,
                                          unsigned_type>>)
                    {
                        return util::detail::iterator_datapar_compatible_v<Iter,
                            traits::policy_datapar_backend_t<ExPolicy>>;
                    }
                }
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Assigns count consecutive values, starting at value, to the elements at
    // first: packs of Packs where they are aligned (or all of them unaligned,
    // where the elements never reach the alignment of a pack), single
    // elements before and after them. A pack holds the value of its first
    // lane plus the lane indices (vector_pack_iota); the next pack adds the
    // number of lanes to each lane. It only stores, as the element-wise loop
    // does, and reads no element (they may be uninitialized). The value type
    // of Iter is unsigned (see the hpx_invoke overload below), so that the
    // increments and additions wrap.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Packs>
    struct datapar_iota_store_n
    {
        using value_type = std::iter_value_t<Iter>;
        using V = traits::datapar_pack_t<Packs, value_type>;

        template <bool Aligned>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void store_pack(V& pack, Iter it)
        {
            if constexpr (Aligned)
            {
                traits::vector_pack_store<V, value_type>::aligned(pack, it);
            }
            else
            {
                traits::vector_pack_store<V, value_type>::unaligned(pack, it);
            }
        }

        // Stores packs packs of consecutive values from value on at first:
        // four packs at a time, each advanced by four packs' lanes, so that
        // the additions don't wait for each other (one pack advanced by its
        // lanes after each store waits for the latency of the addition), then
        // the remaining packs one by one. The number of lanes converted to the
        // element type wraps as the values do. Not inlined: it is called once
        // per chunk, and as a function of its own the compiler inlines the
        // backend's stores and additions into its loop however large the
        // caller has grown (inlined into the algorithm, GCC 13 called them
        // once per pack, which made the loop slower than the element-wise
        // one).
        template <bool Aligned>
        HPX_HOST_DEVICE HPX_NOINLINE static Iter store_packs(
            Iter first, std::size_t packs, value_type const value)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;
            V const step(static_cast<value_type>(size));
            V pack0 = traits::vector_pack_iota<V>() + V(value);
            if (packs >= 4)
            {
                V const step4(static_cast<value_type>(4 * size));
                V pack1 = pack0 + step;
                V pack2 = pack1 + step;
                V pack3 = pack2 + step;
                for (/* */; packs >= 4; packs -= 4)
                {
                    store_pack<Aligned>(pack0, first);
                    store_pack<Aligned>(pack1, std::next(first, size));
                    store_pack<Aligned>(pack2, std::next(first, 2 * size));
                    store_pack<Aligned>(pack3, std::next(first, 3 * size));
                    pack0 = pack0 + step4;
                    pack1 = pack1 + step4;
                    pack2 = pack2 + step4;
                    pack3 = pack3 + step4;
                    std::advance(first, 4 * size);
                }
            }
            for (/* */; packs != 0; --packs)
            {
                store_pack<Aligned>(pack0, first);
                pack0 = pack0 + step;
                std::advance(first, size);
            }
            return first;
        }

        HPX_HOST_DEVICE HPX_FORCEINLINE static Iter call(
            Iter first, std::size_t count, value_type value)
        {
            constexpr std::size_t size = traits::vector_pack_size_v<V>;

            std::size_t len = count;
            if constexpr (size != 1)
            {
                // at most size - 1 single elements reach the alignment of a
                // pack
                for (std::size_t i = 1; i < size && len != 0 &&
                    !util::detail::is_pack_aligned<V>(first);
                    (void) ++i, --len)
                {
                    *first = value;
                    ++first;
                    ++value;
                }

                if (len >= size)
                {
                    // the packs stay aligned after the first one only where
                    // a pack's bytes are a multiple of its alignment (not for
                    // packs of 3 lanes, for one)
                    constexpr bool stride_keeps_alignment =
                        (size * sizeof(value_type)) %
                            traits::vector_pack_alignment_v<V> ==
                        0;

                    std::size_t const packs = len / size;
                    first = (stride_keeps_alignment &&
                                util::detail::is_pack_aligned<V>(first)) ?
                        store_packs<true>(first, packs, value) :
                        store_packs<false>(first, packs, value);
                    len -= packs * size;
                    value = static_cast<value_type>(value + packs * size);
                }
            }

            // the remaining elements, fewer than a pack
            for (/* */; len != 0; --len)
            {
                *first = value;
                ++first;
                ++value;
            }
            return first;
        }
    };

    // The vectorpack policies and the others take the kernel where
    // datapar_iota_applies accepts the call, with the packs of
    // datapar_kernel_policy_t<ExPolicy>; the element-wise loop otherwise (see
    // sequential_iota_n_helper). The kernel stores through a pointer to the
    // unsigned type of the elements (which may access them) the first value
    // converted to it, modulo 2^n as the element-wise loop's conversion to
    // the element type, so the elements get the same values.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T>
        requires(datapar_iota_applies<ExPolicy, Iter, T>())
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(
        sequential_iota_n_t<ExPolicy>, Iter first, std::size_t count, T value)
    {
        using unsigned_type = std::make_unsigned_t<std::iter_value_t<Iter>>;
        datapar_iota_store_n<unsigned_type*, datapar_kernel_packs_t<ExPolicy>>::
            call(reinterpret_cast<unsigned_type*>(std::to_address(first)),
                count, static_cast<unsigned_type>(value));
        return std::next(first, count);
    }
}    // namespace hpx::parallel::detail

#endif
