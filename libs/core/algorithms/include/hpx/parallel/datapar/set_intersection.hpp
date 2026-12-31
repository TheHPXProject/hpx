//  Copyright (c) 2026 praykaria31
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/parallel/algorithms/set_intersection.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <concepts>
#include <iterator>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    template <typename Policy, typename I1, typename S1, typename I2,
        typename S2, typename Comp, typename P1, typename P2>
    constexpr bool sorted_prefix_simd_eligible() noexcept
    {
        using value_type = std::iter_value_t<I1>;
        using backend = traits::policy_datapar_backend_t<Policy>;
        if constexpr (std::contiguous_iterator<I1> &&
            std::contiguous_iterator<I2> && std::sized_sentinel_for<S1, I1> &&
            std::sized_sentinel_for<S2, I2> &&
            std::same_as<value_type, std::iter_value_t<I2>> &&
            std::integral<value_type> && !std::same_as<value_type, bool> &&
            !std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<I1>>> &&
            !std::is_volatile_v<
                std::remove_reference_t<std::iter_reference_t<I2>>>)
        {
            if constexpr (util::detail::iterator_datapar_compatible_v<I1,
                              backend> &&
                util::detail::iterator_datapar_compatible_v<I2, backend> &&
                datapar_kernel_value_type_v<value_type, backend> &&
                datapar_order_v<std::decay_t<Comp>, value_type> ==
                    datapar_order::ascending &&
                datapar_identity_v<std::decay_t<P1>> &&
                datapar_identity_v<std::decay_t<P2>>)
            {
                using pack = traits::datapar_pack_t<
                    traits::policy_datapar_packs_t<Policy>, value_type>;
                return traits::vector_pack_size_v<pack> > 1;
            }
        }
        return false;
    }

    // The caller has already advanced one element on this side. Consume
    // only keys strictly before the opposing key.
    template <typename Pack, bool UseSimd = true, typename Iter, typename Sent,
        typename T, typename KeepGoing>
    HPX_FORCEINLINE void skip_sorted_prefix(
        Iter& first, Sent last, T key, KeepGoing keep_going)
    {
        using difference_type = std::iter_difference_t<Iter>;
        constexpr auto width =
            static_cast<difference_type>(traits::vector_pack_size_v<Pack>);
        while (first != last && *first < key && keep_going())
        {
            if (last - first >= width && first[width - 1] < key)
            {
                first += width;
                continue;
            }
            if constexpr (UseSimd && width > 2)
            {
                if (last - first >= width && first[1] < key)
                {
                    auto const values =
                        traits::vector_pack_load<Pack, T>::unaligned(first);
                    first += static_cast<difference_type>(
                        traits::find_first_of(!(values < Pack(key))));
                    return;
                }
            }
            ++first;
        }
    }

    HPX_CXX_CORE_EXPORT template <typename Pack, bool UseSimd = true,
        typename I1, typename S1, typename I2, typename S2, typename Out>
    constexpr util::in_in_out_result<I1, I2, Out> guarded_set_intersection(
        I1 first1, S1 last1, I2 first2, S2 last2, Out dest)
    {
        while (first1 != last1 && first2 != last2)
        {
            auto const key1 = *first1;
            auto const key2 = *first2;
            if (key1 < key2)
            {
                skip_sorted_prefix<Pack, UseSimd>(
                    ++first1, last1, key2, [] { return true; });
            }
            else if (key2 < key1)
            {
                skip_sorted_prefix<Pack, UseSimd>(
                    ++first2, last2, key1, [] { return true; });
            }
            else
            {
                *dest++ = *first1++;
                ++first2;
            }
        }
        return {first1, first2, dest};
    }

    HPX_CXX_CORE_EXPORT template <typename Policy, typename I1, typename S1,
        typename I2, typename S2, typename Out, typename Comp, typename P1,
        typename P2>
        requires(hpx::is_vectorpack_execution_policy_v<Policy> &&
            sorted_prefix_simd_eligible<Policy, I1, S1, I2, S2, Comp, P1, P2>())
    constexpr util::in_in_out_result<I1, I2, Out> hpx_invoke(
        sequential_set_intersection_t<Policy>, I1 first1, S1 last1, I2 first2,
        S2 last2, Out dest, Comp&& comp, P1&& proj1, P2&& proj2)
    {
        if (std::is_constant_evaluated())
        {
            return sequential_set_intersection_t<Policy>::invoke_default(first1,
                last1, first2, last2, dest, HPX_FORWARD(Comp, comp),
                HPX_FORWARD(P1, proj1), HPX_FORWARD(P2, proj2));
        }

        using pack =
            traits::datapar_pack_t<traits::policy_datapar_packs_t<Policy>,
                std::iter_value_t<I1>>;
        return guarded_set_intersection<pack>(
            first1, last1, first2, last2, dest);
    }
}    // namespace hpx::parallel::detail

#endif
