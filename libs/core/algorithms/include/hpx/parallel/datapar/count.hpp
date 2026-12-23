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
#include <hpx/parallel/algorithms/detail/count.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Whether Pred, called with the results of Proj for packs, gives the mask
    // of these packs.
    template <typename Pack, typename Pred, typename Proj>
    concept datapar_count_predicate =
        requires(Pred& pred, Proj& proj, Pack const& pack) {
            requires std::is_same_v<std::remove_cvref_t<decltype(HPX_INVOKE(
                                        pred, HPX_INVOKE(proj, pack)))>,
                traits::vector_pack_mask_type_t<Pack>>;
        };

    // Whether count and count_if with ExPolicy on a range of Iter run the
    // kernel below: for the vectorpack policies on contiguous ranges whose
    // masks the backend can count in packs. The kernel has copies of the
    // predicate and the projection. The other calls run the loops of
    // sequential_count.
    template <typename ExPolicy, typename Iter, typename Pred, typename Proj>
    constexpr bool datapar_count_applies() noexcept
    {
        // (nested, the value type is named only for contiguous iterators, the
        // packs only for value types the backend puts into packs)
        if constexpr (hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter> &&
            std::is_copy_constructible_v<Pred> &&
            std::is_copy_constructible_v<Proj>)
        {
            using value_type = std::iter_value_t<Iter>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<Iter>>> &&
                datapar_kernel_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>> &&
                util::detail::iterator_datapar_compatible_v<Iter,
                    traits::policy_datapar_backend_t<ExPolicy>>)
            {
                using pack = traits::datapar_pack_t<
                    traits::policy_datapar_packs_t<ExPolicy>, value_type>;
                if constexpr (traits::is_vector_pack_v<pack>)
                {
                    if constexpr (traits::vector_pack_counter<pack>::is_fast)
                    {
                        return datapar_count_predicate<pack, Pred, Proj>;
                    }
                }
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    // The lanes of the pack starting at first for which the predicate holds.
    // (always inlined, as the functions below: gcc may otherwise call it for
    // each pack)
    template <typename Pack, typename T, typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto datapar_count_mask(
        T const* first, Pred& pred, Proj& proj)
    {
        Pack const pack = traits::vector_pack_load<Pack, T>::unaligned(first);
        return HPX_INVOKE(pred, HPX_INVOKE(proj, pack));
    }

    // Counts the elements of blocks of four packs, at most as many as the
    // counters can hold. Four running counts: each addition waits for the one
    // before it, and one running count alone would leave most of the vector
    // units idle.
    template <typename Pack, typename T, typename Pred, typename Proj>
    HPX_HOST_DEVICE HPX_FORCEINLINE std::size_t datapar_count_blocks(
        T const* const first, std::size_t const count, Pred& pred, Proj& proj)
    {
        using counter = traits::vector_pack_counter<Pack>;
        using counts = typename counter::type;
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;

        counts count0(static_cast<typename counts::value_type>(0));
        counts count1 = count0, count2 = count0, count3 = count0;
        for (std::size_t i = 0; i != count; i += 4 * lanes)
        {
            count0 = counter::add(
                count0, datapar_count_mask<Pack>(first + i, pred, proj));
            count1 = counter::add(count1,
                datapar_count_mask<Pack>(first + i + lanes, pred, proj));
            count2 = counter::add(count2,
                datapar_count_mask<Pack>(first + i + 2 * lanes, pred, proj));
            count3 = counter::add(count3,
                datapar_count_mask<Pack>(first + i + 3 * lanes, pred, proj));
        }
        return counter::total(
            counts(counts(count0 + count1) + counts(count2 + count3)));
    }

    // Not inlined: the parallel algorithms inline their parts into large
    // functions, where gcc then stops inlining the operations on the packs.
    HPX_CXX_CORE_EXPORT template <typename Pack, typename T, typename Pred,
        typename Proj>
    HPX_HOST_DEVICE HPX_NOINLINE std::size_t datapar_count_kernel(
        T const* first, std::size_t count, Pred pred, Proj proj)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;
        constexpr std::size_t block = 4 * lanes;
        constexpr std::size_t max_elements =
            traits::vector_pack_counter<Pack>::max_elements / block * block;

        std::size_t result = 0;
        while (count >= block)
        {
            std::size_t const part =
                (std::min) (count / block * block, max_elements);
            result += datapar_count_blocks<Pack>(first, part, pred, proj);
            first += part;
            count -= part;
        }

        // Less than four packs are left: adding up the lanes of a running
        // count would take longer than counting the lanes of their masks.
        for (/**/; count >= lanes; first += lanes, count -= lanes)
        {
            result +=
                traits::count_bits(datapar_count_mask<Pack>(first, pred, proj));
        }
        return result +
            static_cast<std::size_t>(
                std::count_if(first, first + count, [&](T const& value) {
                    return static_cast<bool>(
                        HPX_INVOKE(pred, HPX_INVOKE(proj, value)));
                }));
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
        requires(datapar_count_applies<ExPolicy, Iter, Pred, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE auto hpx_invoke(
        sequential_count_t<ExPolicy>, Iter part_begin, std::size_t part_size,
        Pred& pred, Proj& proj)
    {
        using pack =
            traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                std::iter_value_t<Iter>>;
        return static_cast<
            typename std::iterator_traits<Iter>::difference_type>(
            datapar_count_kernel<pack>(
                std::to_address(part_begin), part_size, pred, proj));
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename Pred, typename Proj>
        requires(std::sized_sentinel_for<Sent, Iter> &&
            datapar_count_applies<ExPolicy, Iter, Pred, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE auto hpx_invoke(
        sequential_count_t<ExPolicy> tag, Iter first, Sent last, Pred& pred,
        Proj& proj)
    {
        return hpx_invoke(
            tag, first, static_cast<std::size_t>(last - first), pred, proj);
    }
}    // namespace hpx::parallel::detail

#endif
