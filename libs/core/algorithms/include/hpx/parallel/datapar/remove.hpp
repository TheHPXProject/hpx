//  Copyright (c) 2026 Bhoomish Gupta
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
#include <hpx/parallel/algorithms/detail/remove.hpp>
#include <hpx/parallel/datapar/count.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <bit>
#include <iterator>
#include <memory>
#include <numeric>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // The packs of elements of Iter the kernels run with for ExPolicy.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter>
    using datapar_remove_pack_t =
        traits::datapar_pack_t<datapar_kernel_packs_t<ExPolicy>,
            std::iter_value_t<Iter>>;

    // The predicate the kernels call in place of pred: the one that compares
    // packs for a comparison bound to a value (see
    // datapar_unary_pack_function), if the elements reach the predicate
    // unchanged.
    template <typename T, typename Proj, typename Pred>
    constexpr auto datapar_remove_predicate(Pred const& pred)
    {
        if constexpr (datapar_identity_v<Proj>)
        {
            return datapar_unary_pack_function<T>(pred);
        }
        else
        {
            return pred;
        }
    }

    // Whether the kernels compress the packs: where the backend has a pack
    // operation for it and a pack has at least four lanes. Otherwise they
    // only call the predicate with packs and move the elements kept one by
    // one.
    template <typename Pack>
    inline constexpr bool datapar_remove_compresses_v =
        traits::vector_pack_compresses_v<Pack> &&
        traits::vector_pack_size_v<Pack> >= 4;

    // Whether the kernels below run with ExPolicy on a range of Iter, for any
    // predicate: for contiguous, non-volatile ranges of value types the
    // backend puts into packs of 2 to 64 lanes. The policies other than the
    // vectorpack ones need a backend with fast pack operations
    // (datapar_policy_takes_kernel_v) that compresses them (without that the
    // element-wise loop is as fast). Step 2 of the parallel algorithm calls
    // no predicate and needs no more.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter>
    constexpr bool datapar_remove_range_applies() noexcept
    {
        // (nested, the value type is named only for contiguous iterators, the
        // packs only for value types the backend puts into packs)
        if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<Iter>>> &&
                datapar_kernel_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>> &&
                util::detail::iterator_datapar_compatible_v<Iter,
                    traits::policy_datapar_backend_t<ExPolicy>>)
            {
                using pack = datapar_remove_pack_t<ExPolicy, Iter>;
                if constexpr (traits::is_vector_pack_v<pack> &&
                    traits::vector_pack_size_v<pack> > 1 &&
                    traits::vector_pack_size_v<pack> <= 64)
                {
                    return hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
                        datapar_remove_compresses_v<pack>;
                }
            }
        }
        return false;
    }

    // remove's predicate: its value compared with the elements as given (a
    // pack would convert it to the element type first, 2.5 to 2 for int)
    template <typename Pred>
    inline constexpr bool datapar_remove_compares_to_v = false;

    template <typename V>
    inline constexpr bool datapar_remove_compares_to_v<compare_to<V>> = true;

    // Whether remove and remove_if with ExPolicy on a range of Iter run the
    // kernels below, for the whole range and for step 1 of the parallel
    // algorithm: where datapar_remove_range_applies says so, for a predicate
    // that gives the mask of a pack. The policies other than the vectorpack
    // ones need an identity projection and a predicate known to give the same
    // results for packs: a comparison bound to a value (remove compares with
    // its value) or one marked with hpx::simd_safe. remove's comparison with
    // a value of another type than the elements stays element-wise for all
    // policies.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
    constexpr bool datapar_remove_if_applies() noexcept
    {
        if constexpr (datapar_remove_range_applies<ExPolicy, Iter>() &&
            std::is_copy_constructible_v<Pred> &&
            std::is_copy_constructible_v<Proj>)
        {
            using value_type = std::iter_value_t<Iter>;
            if constexpr (datapar_remove_compares_to_v<Pred> &&
                !datapar_bound_comparison_v<Pred, value_type>)
            {
                return false;
            }
            else if constexpr (hpx::is_vectorpack_execution_policy_v<
                                   ExPolicy> ||
                (datapar_identity_v<Proj> &&
                    (datapar_wrapped_bound_comparison<Pred, value_type>() ||
                        hpx::traits::is_simd_safe_v<Pred, value_type>) ))
            {
                using predicate =
                    decltype(datapar_remove_predicate<value_type, Proj>(
                        std::declval<Pred const&>()));
                return datapar_count_predicate<
                    datapar_remove_pack_t<ExPolicy, Iter>, predicate,
                    datapar_kernel_projection_t<Proj>>;
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Stores the elements of the pack at src whose bit in removed is not set
    // at dest, in their order; returns the end of the elements stored. dest
    // doesn't pass src: a store of a whole pack at dest writes only elements
    // that are already loaded.
    template <typename Pack, typename T, typename Mask>
    HPX_FORCEINLINE T* datapar_remove_store(
        Pack const& pack, Mask const& removed, T const* src, T* dest)
    {
        if constexpr (datapar_remove_compresses_v<Pack>)
        {
            return traits::vector_pack_compress_store_unsafe(
                pack, !removed, dest);
        }
        else
        {
            constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;
            // (dest doesn't pass the element read)
            std::for_each_n(src, lanes,
                [&dest, bits = traits::vector_pack_mask_to_bits(removed)](
                    T const& value) mutable {
                    if ((bits & 1) == 0)
                    {
                        *dest = value;
                        ++dest;
                    }
                    bits >>= 1;
                });
            return dest;
        }
    }

    // Removes the elements of [first, first + count) the predicate holds for,
    // keeping the order of the others; returns the end of the elements kept.
    // The packs before the first one with an element to remove stay where
    // they are. The predicate is called once for each pack and element.
    template <typename Pack, typename T, typename Pred, typename Proj>
    T* datapar_remove_if_n(T* first, std::size_t count, Pred pred, Proj proj)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;
        T* const last = first + count;

        // the packs whose elements are all kept, then the first pack with an
        // element to remove, compacted with the mask already computed
        T* dest = first;
        for (; static_cast<std::size_t>(last - first) >= lanes; first += lanes)
        {
            Pack const pack =
                traits::vector_pack_load<Pack, T>::unaligned(first);
            auto const removed = HPX_INVOKE(pred, HPX_INVOKE(proj, pack));
            if (traits::any_of(removed))
            {
                dest = datapar_remove_store(pack, removed, first, first);
                first += lanes;
                break;
            }
            dest += lanes;
        }

        for (; static_cast<std::size_t>(last - first) >= lanes; first += lanes)
        {
            Pack const pack =
                traits::vector_pack_load<Pack, T>::unaligned(first);
            dest = datapar_remove_store(
                pack, HPX_INVOKE(pred, HPX_INVOKE(proj, pack)), first, dest);
        }

        // (the remaining elements one by one, as the iterator's reference, as
        // the element-wise loop passes them; dest may be equal to first)
        std::for_each(first, last, [&](T& value) {
            if (!HPX_INVOKE(pred, HPX_INVOKE(proj, value)))
            {
                *dest = value;
                ++dest;
            }
        });
        return dest;
    }

    // Flags and bits, eight lanes at a time where a bool is one byte and
    // the bytes of an integer are in memory from its lowest one on: the
    // eight flags of eight bits (bit i to the byte of flag i, 0 or 1), and
    // the eight bits of eight flags (the flag of byte i to bit i).
    inline constexpr bool datapar_flags_are_bytes_v =
        sizeof(bool) == 1 && std::endian::native == std::endian::little;

    HPX_FORCEINLINE void datapar_store_flags8(
        std::uint64_t const bits, bool* flags) noexcept
    {
        // byte i keeps bit i of the bits copied into all bytes, then becomes
        // 0 or 1
        std::uint64_t const lanes =
            ((bits & 0xff) * 0x0101010101010101) & 0x8040201008040201;
        std::uint64_t const bytes =
            ((lanes + 0x7f7f7f7f7f7f7f7f) >> 7) & 0x0101010101010101;
        std::memcpy(flags, &bytes, 8);
    }

    HPX_FORCEINLINE std::uint64_t datapar_load_flags8(
        bool const* flags) noexcept
    {
        // the multiplication moves the low bit of byte i to bit 56 + i
        std::uint64_t bytes;
        std::memcpy(&bytes, flags, 8);
        return ((bytes & 0x0101010101010101) * 0x0102040810204080) >> 56;
    }

    // the flags of the lanes of a pack from its bits (the first lane is the
    // lowest bit)
    template <std::size_t Lanes>
    HPX_FORCEINLINE void datapar_store_flags(
        std::uint64_t const bits, bool* flags) noexcept
    {
        if constexpr (datapar_flags_are_bytes_v && Lanes % 8 == 0)
        {
            [&]<std::size_t... G>(std::index_sequence<G...>) {
                (datapar_store_flags8(bits >> (8 * G), flags + 8 * G), ...);
            }(std::make_index_sequence<Lanes / 8>());
        }
        else
        {
            std::generate_n(flags, Lanes, [b = bits]() mutable {
                bool const flag = (b & 1) != 0;
                b >>= 1;
                return flag;
            });
        }
    }

    // the bits of the lanes of a pack from their flags
    template <std::size_t Lanes>
    HPX_FORCEINLINE std::uint64_t datapar_load_flags(bool const* flags) noexcept
    {
        if constexpr (datapar_flags_are_bytes_v && Lanes % 8 == 0)
        {
            return [&]<std::size_t... G>(std::index_sequence<G...>) {
                return ((datapar_load_flags8(flags + 8 * G) << (8 * G)) | ...);
            }(std::make_index_sequence<Lanes / 8>());
        }
        else
        {
            return std::accumulate(std::make_reverse_iterator(flags + Lanes),
                std::make_reverse_iterator(flags), std::uint64_t(0),
                [](std::uint64_t const higher, bool const flag) {
                    return (higher << 1) | static_cast<std::uint64_t>(flag);
                });
        }
    }

    // Step 1 of the parallel algorithm: stores for each element of
    // [first, first + count) whether the predicate holds for it.
    template <typename Pack, typename T, typename Pred, typename Proj>
    void datapar_remove_if_flags_n(
        T* first, std::size_t count, bool* flags, Pred pred, Proj proj)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;
        for (; count >= lanes; count -= lanes, first += lanes, flags += lanes)
        {
            Pack const pack =
                traits::vector_pack_load<Pack, T>::unaligned(first);
            datapar_store_flags<lanes>(
                traits::vector_pack_mask_to_bits(
                    HPX_INVOKE(pred, HPX_INVOKE(proj, pack))),
                flags);
        }

        std::transform(first, first + count, flags, [&](T& value) {
            return static_cast<bool>(HPX_INVOKE(pred, HPX_INVOKE(proj, value)));
        });
    }

    // Step 2: moves the elements of [first, first + count) whose flag is not
    // set to the front, in their order; returns the end of the elements kept.
    // The ones before the first flag that is set stay where they are.
    template <typename Pack, typename T>
    T* datapar_remove_flagged_n(T* first, bool const* flags, std::size_t count)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;
        using mask_type = traits::vector_pack_mask_type_t<Pack>;

        bool const* const flags_end = flags + count;
        bool const* const removed = std::find(flags, flags_end, true);
        std::size_t const kept = static_cast<std::size_t>(removed - flags);

        T* dest = first + kept;
        T const* src = dest;
        flags = removed;
        count -= kept;

        for (; count >= lanes; count -= lanes, src += lanes, flags += lanes)
        {
            std::uint64_t const bits = datapar_load_flags<lanes>(flags);
            dest = datapar_remove_store(
                traits::vector_pack_load<Pack, T>::unaligned(src),
                traits::vector_pack_mask_from_bits<mask_type>(bits), src, dest);
        }

        std::for_each_n(src, count, [&](T const& value) {
            if (!*flags)
            {
                *dest = value;
                ++dest;
            }
            ++flags;
        });
        return dest;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The vectorpack policies run the default implementation without packs
    // where the kernels don't apply, the others take the kernels where
    // datapar_remove_if_applies accepts the call.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (datapar_remove_if_applies<ExPolicy, Iter, std::decay_t<Pred>,
                 std::decay_t<Proj>>() &&
                std::sized_sentinel_for<Sent, Iter>) )
    Iter hpx_invoke(sequential_remove_if_t<ExPolicy>, Iter first, Sent last,
        Pred& pred, Proj& proj)
    {
        if constexpr (datapar_remove_if_applies<ExPolicy, Iter,
                          std::decay_t<Pred>, std::decay_t<Proj>>() &&
            std::sized_sentinel_for<Sent, Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            value_type* const begin = std::to_address(first);
            value_type* const end =
                datapar_remove_if_n<datapar_remove_pack_t<ExPolicy, Iter>>(
                    begin, static_cast<std::size_t>(last - first),
                    datapar_remove_predicate<value_type, std::decay_t<Proj>>(
                        pred),
                    hpx::traits::identity_projection_for(proj));
            return std::next(first, end - begin);
        }
        else
        {
            return sequential_remove_if<decltype(ExPolicy::to_non_simd())>(
                first, last, pred, proj);
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_remove_if_applies<ExPolicy, Iter, std::decay_t<Pred>,
                std::decay_t<Proj>>())
    void hpx_invoke(sequential_remove_if_t<ExPolicy>, Iter part_begin,
        std::size_t part_size, bool* flags, Pred& pred, Proj& proj)
    {
        if constexpr (datapar_remove_if_applies<ExPolicy, Iter,
                          std::decay_t<Pred>, std::decay_t<Proj>>())
        {
            using value_type = std::iter_value_t<Iter>;
            datapar_remove_if_flags_n<datapar_remove_pack_t<ExPolicy, Iter>>(
                std::to_address(part_begin), part_size, flags,
                datapar_remove_predicate<value_type, std::decay_t<Proj>>(pred),
                hpx::traits::identity_projection_for(proj));
        }
        else
        {
            sequential_remove_if<decltype(ExPolicy::to_non_simd())>(
                part_begin, part_size, flags, pred, proj);
        }
    }

    // (step 2 calls no predicate, see datapar_remove_range_applies)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_remove_range_applies<ExPolicy, Iter>())
    Iter hpx_invoke(sequential_remove_if_t<ExPolicy>, Iter first,
        bool const* flags, std::size_t count)
    {
        if constexpr (datapar_remove_range_applies<ExPolicy, Iter>())
        {
            using value_type = std::iter_value_t<Iter>;
            value_type* const begin = std::to_address(first);
            value_type* const end =
                datapar_remove_flagged_n<datapar_remove_pack_t<ExPolicy, Iter>>(
                    begin, flags, count);
            return std::next(first, end - begin);
        }
        else
        {
            return sequential_remove_if<decltype(ExPolicy::to_non_simd())>(
                first, flags, count);
        }
    }
}    // namespace hpx::parallel::detail

#endif
