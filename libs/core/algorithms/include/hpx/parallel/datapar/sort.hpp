//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file parallel/datapar/sort.hpp
/// Vectorized sort of short contiguous ranges of arithmetic keys with bitonic
/// networks (Batcher, AFIPS 1968), the customization of sort_short_range_t
/// for the leaves of hpx::sort and hpx::radix_sort.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/parallel/algorithms/detail/pdq_block_sort.hpp>
#include <hpx/parallel/datapar/bitonic.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <bit>
#include <functional>
#include <limits>
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    // Whether and up to how many elements of T the vectorized small sort
    // handles: where the backend of the packs has the shuffles of the
    // networks (has_bitonic_network) and fast pack operations (the emulation
    // runs each pack operation as a loop over the lanes, which is slower
    // than the scalar sort).
    // Packs are the packs they sort in (see traits::datapar_packs).
    template <typename T, typename Packs = traits::datapar_packs<>,
        typename Enable = void>
    struct datapar_sort_int_traits
    {
        static constexpr bool enabled = false;
        static constexpr std::size_t width = 1;
        static constexpr std::size_t max_elems = 0;
    };

#if defined(HPX_HAVE_DATAPAR_BITONIC_NETWORK)
    template <typename T, typename Packs>
    struct datapar_sort_int_traits<T, Packs,
        std::enable_if_t<std::is_integral_v<T> && !std::is_same_v<T, bool> &&
            (sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8) &&
            // the networks need a power of two lanes, and some backends (EVE)
            // have no packs of other sizes: don't name them
            (Packs::lanes == 0 || std::has_single_bit(Packs::lanes)) &&
            // (nor name the packs of a backend that has none of T, or that
            // can't run the networks)
            traits::datapar_backend_traits<
                typename Packs::backend>::has_bitonic_network &&
            traits::datapar_backend_traits<
                typename Packs::backend>::template has_packs_of<T>>>
    {
        using pack_type = traits::datapar_pack_t<Packs, T>;
        using backend_traits =
            traits::datapar_backend_traits<typename Packs::backend>;
        static constexpr std::size_t width =
            traits::vector_pack_size_v<pack_type>;
        static constexpr bool enabled = traits::is_vector_pack_v<pack_type> &&
            backend_traits::has_fast_pack_operations && width >= 4 &&
            std::has_single_bit(width);

        // up to four packs, at most 64 elements
        static constexpr std::size_t max_elems = !enabled ? 0 :
            (4 * width <= 64)                             ? 4 * width :
            (2 * width <= 64)                             ? 2 * width :
                                                            width;
    };
#endif

    // Integral keys, and float and double keys mapped to unsigned integers
    // with the same order.
    template <typename T, typename Packs = traits::datapar_packs<>>
    struct datapar_sort_key_traits
    {
        static constexpr bool is_floating_point =
            std::is_same_v<T, float> || std::is_same_v<T, double>;
        using key_type = std::conditional_t<is_floating_point,
            std::conditional_t<std::is_same_v<T, float>, std::uint32_t,
                std::uint64_t>,
            T>;
        static constexpr bool enabled =
            datapar_sort_int_traits<key_type, Packs>::enabled;
        static constexpr std::size_t max_elems =
            datapar_sort_int_traits<key_type, Packs>::max_elems;
        static constexpr std::size_t width =
            datapar_sort_int_traits<key_type, Packs>::width;
    };

    namespace datapar_sort {

        // the largest range datapar_sort_small_key sorts with the networks
        inline constexpr std::size_t max_network_elems = 128;

#if defined(HPX_HAVE_DATAPAR_BITONIC_NETWORK)
        // lane i is compared with its mirror lane in its block of Stage
        // lanes, the lane in the upper half of the block takes the second
        template <std::size_t Stage, bool Descending, typename V>
        [[nodiscard]] HPX_FORCEINLINE V mirror_exchange(V v) noexcept
        {
            V const partner = datapar_bitonic::mirror<Stage>(v);
            return traits::vector_pack_blend_adjacent<Stage / 2>(
                datapar_bitonic::first_of<Descending>(v, partner),
                datapar_bitonic::second_of<Descending>(v, partner));
        }

        // sort a pack: blocks of 2, 4, ..., size lanes are made sorted, each
        // from two sorted halves
        template <std::size_t Stage, bool Descending, typename V>
        [[nodiscard]] V sort_pack_stages(V v) noexcept
        {
            if constexpr (Stage > traits::vector_pack_size_v<V>)
            {
                return v;
            }
            else
            {
                return sort_pack_stages<Stage * 2, Descending>(
                    datapar_bitonic::sort_bitonic<Stage / 4, Descending>(
                        mirror_exchange<Stage, Descending>(v)));
            }
        }

        template <bool Descending, typename V>
        [[nodiscard]] V sort_pack(V v) noexcept
        {
            return sort_pack_stages<2, Descending>(v);
        }

        template <typename V, typename T>
        [[nodiscard]] HPX_FORCEINLINE V load(T const* p) noexcept
        {
            return traits::vector_pack_load<V, T>::unaligned(p);
        }

        template <typename V, typename T>
        HPX_FORCEINLINE void store(V v, T* p) noexcept
        {
            // the backends take the pack and the pointer as lvalues
            traits::vector_pack_store<V, T>::unaligned(v, p);
        }

        // sort Packs (1, 2 or 4) full packs at p
        template <std::size_t Packs, bool Descending, typename V, typename T>
        void sort_packs(T* p) noexcept
        {
            constexpr std::size_t w = traits::vector_pack_size_v<V>;
            if constexpr (Packs == 1)
            {
                store(sort_pack<Descending>(load<V>(p)), p);
            }
            else if constexpr (Packs == 2)
            {
                V lo, hi;
                datapar_bitonic::merge<Descending>(
                    sort_pack<Descending>(load<V>(p)),
                    sort_pack<Descending>(load<V>(p + w)), lo, hi);
                store(lo, p);
                store(hi, p + w);
            }
            else
            {
                static_assert(Packs == 4);
                V a0, a1, a2, a3;
                datapar_bitonic::merge<Descending>(
                    sort_pack<Descending>(load<V>(p)),
                    sort_pack<Descending>(load<V>(p + w)), a0, a1);
                datapar_bitonic::merge<Descending>(
                    sort_pack<Descending>(load<V>(p + 2 * w)),
                    sort_pack<Descending>(load<V>(p + 3 * w)), a2, a3);

                // merge the sorted runs (a0, a1) and (a2, a3): comparing with
                // the reversed second run puts the lower half into (m0, m1)
                // and the upper half into (m2, m3), both bitonic
                V const r3 = datapar_bitonic::reverse(a3);
                V const r2 = datapar_bitonic::reverse(a2);
                V const m0 = datapar_bitonic::first_of<Descending>(a0, r3);
                V const m2 = datapar_bitonic::second_of<Descending>(a0, r3);
                V const m1 = datapar_bitonic::first_of<Descending>(a1, r2);
                V const m3 = datapar_bitonic::second_of<Descending>(a1, r2);

                using datapar_bitonic::first_of;
                using datapar_bitonic::second_of;
                using datapar_bitonic::sort_bitonic;
                store(sort_bitonic<w / 2, Descending>(
                          first_of<Descending>(m0, m1)),
                    p);
                store(sort_bitonic<w / 2, Descending>(
                          second_of<Descending>(m0, m1)),
                    p + w);
                store(sort_bitonic<w / 2, Descending>(
                          first_of<Descending>(m2, m3)),
                    p + 2 * w);
                store(sort_bitonic<w / 2, Descending>(
                          second_of<Descending>(m2, m3)),
                    p + 3 * w);
            }
        }

        // sort n <= Packs * width elements: a range shorter than the packs
        // is padded with the last value in the sort order
        template <std::size_t Packs, bool Descending, typename V, typename T>
        void sort_packs_padded(T* a, std::size_t n) noexcept
        {
            constexpr std::size_t capacity =
                Packs * traits::vector_pack_size_v<V>;
            if (n == capacity)
            {
                sort_packs<Packs, Descending, V>(a);
                return;
            }

            constexpr T sentinel = Descending ?
                (std::numeric_limits<T>::lowest)() :
                (std::numeric_limits<T>::max)();
            T buffer[capacity];
            std::memcpy(buffer, a, n * sizeof(T));
            std::fill(buffer + n, buffer + capacity, sentinel);
            sort_packs<Packs, Descending, V>(buffer);
            std::memcpy(a, buffer, n * sizeof(T));
        }

        // sort n <= max_elems integral elements
        template <typename T, bool Descending, typename Packs>
        void sort_small_int(T* a, std::size_t n) noexcept
        {
            using traits_type = datapar_sort_int_traits<T, Packs>;
            using V = typename traits_type::pack_type;
            constexpr std::size_t w = traits_type::width;

            if (n <= w)
            {
                sort_packs_padded<1, Descending, V>(a, n);
            }
            else if constexpr (2 * w <= traits_type::max_elems)
            {
                if (n <= 2 * w)
                {
                    sort_packs_padded<2, Descending, V>(a, n);
                }
                else if constexpr (4 * w <= traits_type::max_elems)
                {
                    sort_packs_padded<4, Descending, V>(a, n);
                }
            }
        }

        // sort n <= 2 * max_elems integral elements: both halves with the
        // networks, then a scalar merge
        template <typename T, bool Descending, typename Packs>
        void sort_int(T* a, std::size_t n) noexcept
        {
            constexpr std::size_t max_elems =
                datapar_sort_int_traits<T, Packs>::max_elems;
            if (n <= max_elems)
            {
                sort_small_int<T, Descending, Packs>(a, n);
                return;
            }

            std::size_t const mid = n / 2;
            sort_small_int<T, Descending, Packs>(a, mid);
            sort_small_int<T, Descending, Packs>(a + mid, n - mid);

            T merged[2 * max_elems];
            if constexpr (Descending)
                std::merge(
                    a, a + mid, a + mid, a + n, merged, std::greater<T>());
            else
                std::merge(a, a + mid, a + mid, a + n, merged, std::less<T>());
            std::memcpy(a, merged, n * sizeof(T));
        }

        // order-preserving map of float and double to unsigned integers (the
        // descending order is mapped to the ascending one)
        template <typename T, bool Descending>
        [[nodiscard]] auto lift_floating_point(T v) noexcept
        {
            using U = typename datapar_sort_key_traits<T>::key_type;
            constexpr int sign_shift = static_cast<int>(sizeof(U) * 8 - 1);
            U const u = std::bit_cast<U>(v);
            U const lifted = static_cast<U>(u ^
                (static_cast<U>(U(0) - (u >> sign_shift)) |
                    (U(1) << sign_shift)));
            return Descending ? static_cast<U>(~lifted) : lifted;
        }

        template <typename T, bool Descending, typename U>
        [[nodiscard]] T unlift_floating_point(U u) noexcept
        {
            constexpr int sign_shift = static_cast<int>(sizeof(U) * 8 - 1);
            if constexpr (Descending)
                u = static_cast<U>(~u);
            return std::bit_cast<T>(static_cast<U>(
                u ^ (((u >> sign_shift) - U(1)) | (U(1) << sign_shift))));
        }
#endif
    }    // namespace datapar_sort

#if defined(HPX_HAVE_DATAPAR_BITONIC_NETWORK)
    // Sort a short range of arithmetic elements in ascending (or descending)
    // order with the vectorized networks of the packs of Packs: up to
    // 2 * max_elems elements (at most 128). Returns false, without touching
    // the range, if it is longer.
    template <typename T, bool Descending, typename Packs>
    bool datapar_sort_small_key(T* a, std::size_t n)
    {
        using key_traits = datapar_sort_key_traits<T, Packs>;
        using key_type = typename key_traits::key_type;
        constexpr std::size_t limit = (std::min) (2 * key_traits::max_elems,
            datapar_sort::max_network_elems);

        if (n > limit)
            return false;
        if (n <= 1)
            return true;

        if constexpr (key_traits::is_floating_point)
        {
            key_type keys[limit];
            std::transform(a, a + n, keys, [](T v) {
                return datapar_sort::lift_floating_point<T, Descending>(v);
            });
            datapar_sort::sort_int<key_type, false, Packs>(keys, n);
            std::transform(keys, keys + n, a, [](key_type k) {
                return datapar_sort::unlift_floating_point<T, Descending>(k);
            });
        }
        else
        {
            datapar_sort::sort_int<T, Descending, Packs>(a, n);
        }
        return true;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The packs a policy sorts in: the native ones of its backend for simd and
    // par_simd and for the policies that aren't vectorpack ones, those of N
    // lanes for (par_)fixed_size_simd<N>.
    template <typename ExPolicy>
    using datapar_sort_packs_t = traits::policy_datapar_packs_t<ExPolicy>;

    // Whether the networks sort the short ranges of T in the order of Comp
    // for ExPolicy. They need keys that aren't volatile (they load and store
    // whole packs) of the types the networks take (see
    // datapar_sort_key_traits), packs of the policy's lanes of at least four
    // lanes and a comparison whose order is known (sort_standard_order_v).
    //
    // The vectorpack policies (simd, par_simd, ...) sort with the packs they
    // name. As the result can't differ from that of another sort (see
    // sort_short_range_t), the other policies (seq, par, ...) take the
    // networks as well, with the native pack, where
    // datapar_policy_takes_kernel_v allows it.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T, typename Comp>
    constexpr bool datapar_sort_applies() noexcept
    {
        if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
            !std::is_volatile_v<T>)
        {
            return datapar_sort_key_traits<std::remove_const_t<T>,
                       datapar_sort_packs_t<ExPolicy>>::enabled &&
                sort_standard_order_v<Comp, T> != sort_order_kind::none;
        }
        else
        {
            return false;
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // Chosen for the vectorpack policies and for all short ranges
    // datapar_sort_applies accepts; the other ranges keep
    // sort_short_range_t's default (the caller sorts them).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T, typename Comp>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_sort_applies<ExPolicy, T, Comp>())
    bool hpx_invoke(
        sort_short_range_t<ExPolicy>, T* first, std::size_t n, Comp const&)
    {
        if constexpr (datapar_sort_applies<ExPolicy, T, Comp>())
        {
            constexpr bool descending =
                sort_standard_order_v<Comp, T> == sort_order_kind::descending;
            return datapar_sort_small_key<T, descending,
                datapar_sort_packs_t<ExPolicy>>(first, n);
        }
        else
        {
            return false;
        }
    }

    // The ranges the networks sort quickly: up to max_elems elements (up to
    // four packs), none where they don't apply.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T, typename Comp>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_sort_applies<ExPolicy, T, Comp>())
    constexpr std::size_t hpx_invoke(sort_short_range_size_t<ExPolicy>,
        std::type_identity<T>, std::type_identity<Comp>) noexcept
    {
        if constexpr (datapar_sort_applies<ExPolicy, T, Comp>())
        {
            return datapar_sort_key_traits<T,
                datapar_sort_packs_t<ExPolicy>>::max_elems;
        }
        else
        {
            return 0;
        }
    }

    // The networks handle a pack of elements in a step of the size of a
    // comparison.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T, typename Comp>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_sort_applies<ExPolicy, T, Comp>())
    constexpr std::size_t hpx_invoke(
        sort_short_range_elements_per_step_t<ExPolicy>, std::type_identity<T>,
        std::type_identity<Comp>) noexcept
    {
        if constexpr (datapar_sort_applies<ExPolicy, T, Comp>())
        {
            return datapar_sort_key_traits<T,
                datapar_sort_packs_t<ExPolicy>>::width;
        }
        else
        {
            return 1;
        }
    }
#endif
}    // namespace hpx::parallel::detail
#endif
