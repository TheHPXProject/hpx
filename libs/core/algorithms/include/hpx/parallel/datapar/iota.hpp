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
#include <iterator>
#include <type_traits>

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
    // incrementable as iota requires.)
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
                    std::remove_reference_t<std::iter_reference_t<Iter>>> &&
                datapar_kernel_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>>)
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<traits::datapar_pack_t<
                                  datapar_kernel_packs_t<ExPolicy>,
                                  value_type>>)
                {
                    return util::detail::iterator_datapar_compatible_v<Iter,
                        traits::policy_datapar_backend_t<ExPolicy>>;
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
    // does, and reads no element (they may be uninitialized).
    HPX_CXX_CORE_EXPORT template <typename Iter, typename Packs>
    struct datapar_iota_store_n
    {
        using value_type = std::iter_value_t<Iter>;
        using V = traits::datapar_pack_t<Packs, value_type>;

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
                    // (the number of lanes converted to the element type
                    // wraps as the values do)
                    V const step(static_cast<value_type>(size));
                    V pack = traits::vector_pack_iota<V>() + V(value);
                    std::size_t const packs = len / size;
                    if (util::detail::is_pack_aligned<V>(first))
                    {
                        for (/* */; len >= size; len -= size)
                        {
                            traits::vector_pack_store<V, value_type>::aligned(
                                pack, first);
                            pack = pack + step;
                            std::advance(first, size);
                        }
                    }
                    else
                    {
                        for (/* */; len >= size; len -= size)
                        {
                            traits::vector_pack_store<V, value_type>::unaligned(
                                pack, first);
                            pack = pack + step;
                            std::advance(first, size);
                        }
                    }
                    value = static_cast<value_type>(value + packs * size);
                }
            }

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
    // datapar_kernel_policy_t<ExPolicy> and the first value converted to the
    // element type; the element-wise loop otherwise (see
    // sequential_iota_n_helper).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T>
        requires(datapar_iota_applies<ExPolicy, Iter, T>())
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(
        sequential_iota_n_t<ExPolicy>, Iter first, std::size_t count, T value)
    {
        return datapar_iota_store_n<Iter,
            datapar_kernel_packs_t<ExPolicy>>::call(first, count,
            static_cast<std::iter_value_t<Iter>>(value));
    }
}    // namespace hpx::parallel::detail

#endif
