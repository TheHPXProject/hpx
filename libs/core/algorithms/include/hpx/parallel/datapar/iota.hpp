//  Copyright (c) 2026 Akshat Singh Rajawat
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/parallel/algorithms/detail/iota.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>

#include <concepts>
#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename T>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(
        sequential_iota_t, ExPolicy&&, Iter first, Sent last, T& value)
    {
        constexpr std::size_t num_lanes =
            hpx::execution::policy_traits<std::decay_t<ExPolicy>>::num_lanes;

        if constexpr (std::contiguous_iterator<Iter> &&
            std::sized_sentinel_for<Sent, Iter> && num_lanes != 1)
        {
            constexpr bool compatible_value =
                std::is_integral_v<T> && requires(T v) {
                    { +v } -> std::same_as<T>;
                };

            if constexpr (compatible_value &&
                std::same_as<std::iter_reference_t<Iter>, T&> &&
                util::detail::iterator_datapar_compatible_v<Iter>)
            {
                using V = traits::vector_pack_type_t<T, num_lanes>;

                std::size_t len = static_cast<std::size_t>(last - first);

                constexpr std::size_t size = traits::vector_pack_size_v<V>;

                // Consecutive packs must preserve the required alignment.
                if constexpr ((size * sizeof(T)) %
                        traits::vector_pack_alignment_v<V> !=
                    0)
                {
                    return sequential_iota_helper(first, last, value);
                }

                for (/* */;
                    len != 0 && !util::detail::is_pack_aligned<V>(first); --len)
                {
                    *first++ = value;
                    ++value;
                }

                if (len >= size)
                {
                    V tmp = traits::vector_pack_iota<V>() + V(value);
                    V const step(static_cast<T>(size));

                    while (len >= 2 * size)
                    {
                        traits::vector_pack_store<V, T>::aligned(tmp, first);
                        std::advance(first, size);

                        tmp = tmp + step;

                        traits::vector_pack_store<V, T>::aligned(tmp, first);
                        std::advance(first, size);

                        len -= 2 * size;

                        if (len < size)
                        {
                            break;
                        }

                        tmp = tmp + step;
                    }

                    if (len >= size)
                    {
                        traits::vector_pack_store<V, T>::aligned(tmp, first);
                        std::advance(first, size);
                        len -= size;
                    }

                    value = traits::get(tmp, size - 1);
                    ++value;
                }

                for (/* */; len != 0; --len)
                {
                    *first++ = value;
                    ++value;
                }

                return first;
            }
        }

        return sequential_iota_helper(first, last, value);
    }
}    // namespace hpx::parallel::detail

#endif
