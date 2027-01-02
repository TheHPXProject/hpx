//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/datastructures.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/parallel/algorithms/detail/copy_if.hpp>
#include <hpx/parallel/algorithms/detail/count.hpp>
#include <hpx/parallel/algorithms/detail/partition_copy.hpp>
#include <hpx/parallel/datapar/copy_if.hpp>
#include <hpx/parallel/datapar/count.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/util/transfer.hpp>

#include <cstddef>
#include <cstdint>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    // The packs of elements of Iter the kernel runs with for ExPolicy.
    template <typename ExPolicy, typename Iter>
    using datapar_partition_copy_pack_t =
        traits::datapar_pack_t<datapar_kernel_packs_t<ExPolicy>,
            std::iter_value_t<Iter>>;

    // The predicate the kernel calls in place of pred: the one that compares
    // packs for a comparison bound to a value (see
    // datapar_unary_pack_function), if the elements reach the predicate
    // unchanged.
    template <typename T, typename Proj, typename Pred>
    constexpr auto datapar_partition_copy_predicate(Pred const& pred)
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

    // Whether the kernel compresses the packs: where the backend has a pack
    // operation for it and a pack has at least four lanes. Otherwise the kernel
    // only calls the predicate with packs and copies the elements one by one,
    // which is faster than compressing two lanes.
    template <typename Pack>
    inline constexpr bool datapar_partition_copy_compresses_v =
        traits::vector_pack_compresses_v<Pack> &&
        traits::vector_pack_size_v<Pack> >= 4;

    // Whether partition_copy with ExPolicy on a range of Iter runs the kernel
    // below, for the whole range and for the parts of the parallel algorithm:
    // for contiguous, non-volatile ranges of value types the backend puts into
    // packs and a predicate that gives the mask of a pack. The policies other
    // than the vectorpack ones need a backend with fast pack operations
    // (datapar_policy_takes_kernel_v) that compresses them (without that the
    // element-wise loop is as fast), an identity projection, and a predicate
    // known to give the same results for packs: a comparison bound to a value
    // or one marked with hpx::simd_safe.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
    constexpr bool datapar_partition_copy_applies() noexcept
    {
        // (nested, the value type is named only for contiguous iterators, the
        // packs only for value types the backend puts into packs)
        if constexpr (datapar_policy_takes_kernel_v<ExPolicy> &&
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
                    traits::policy_datapar_backend_t<ExPolicy>> &&
                (hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
                    (datapar_identity_v<Proj> &&
                        (datapar_wrapped_bound_comparison<Pred, value_type>() ||
                            hpx::traits::is_simd_safe_v<Pred, value_type>) )))
            {
                using pack = datapar_partition_copy_pack_t<ExPolicy, Iter>;
                if constexpr (traits::is_vector_pack_v<pack> &&
                    traits::vector_pack_size_v<pack> > 1)
                {
                    if constexpr (!hpx::is_vectorpack_execution_policy_v<
                                      ExPolicy> &&
                        !datapar_partition_copy_compresses_v<pack>)
                    {
                        return false;
                    }

                    using predicate =
                        decltype(datapar_partition_copy_predicate<value_type,
                            Proj>(std::declval<Pred const&>()));
                    return datapar_count_predicate<pack, predicate,
                        datapar_kernel_projection_t<Proj>>;
                }
            }
        }
        return false;
    }

    // The results of the predicate for the elements of a block, as bits. The
    // mask of the pack starting at element i is passed to keep(i, mask).
    template <typename Pack, typename T, typename Pred, typename Proj,
        typename Keep>
    HPX_FORCEINLINE std::uint64_t datapar_partition_copy_results(
        T const* first, Pred& pred, Proj& proj, Keep&& keep)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;
        std::uint64_t results = 0;
        for (std::size_t i = 0; i != partition_copy_block_size; i += lanes)
        {
            T const* lanes_begin = first + i;
            Pack const pack =
                traits::vector_pack_load<Pack, T>::unaligned(lanes_begin);
            auto const mask = HPX_INVOKE(pred, HPX_INVOKE(proj, pack));
            results |= traits::vector_pack_mask_to_bits(mask) << i;
            keep(i, mask);
        }
        return results;
    }

    ///////////////////////////////////////////////////////////////////////////
    // Copies the count elements starting at first. The elements of the packs
    // are compressed into two buffers (with stores that may write a whole
    // pack), each of which is copied to its destination whenever it fills up:
    // the destinations may not have room for more than the elements they get.
    HPX_CXX_CORE_EXPORT template <typename Pack, typename T, typename OutIter1,
        typename OutIter2, typename Pred, typename Proj>
    std::pair<OutIter1, OutIter2> datapar_partition_copy_kernel(T const* first,
        std::size_t count, OutIter1 dest_true, OutIter2 dest_false, Pred pred,
        Proj proj)
    {
        constexpr std::size_t lanes = traits::vector_pack_size_v<Pack>;
        constexpr std::size_t block_size = partition_copy_block_size;

        // the predicate for single elements
        auto const is_true = [&](std::size_t, T const& value) -> bool {
            return static_cast<bool>(HPX_INVOKE(pred, HPX_INVOKE(proj, value)));
        };

        if constexpr (!datapar_partition_copy_compresses_v<Pack> &&
            block_size % lanes == 0)
        {
            for (/**/; count >= block_size;
                first += block_size, count -= block_size)
            {
                std::uint64_t const results =
                    datapar_partition_copy_results<Pack>(
                        first, pred, proj, [](std::size_t, auto const&) {});
                if (!partition_copy_even_block<4>(first,
                        static_cast<std::size_t>(std::popcount(results)),
                        dest_true, dest_false, [results]() { return results; }))
                {
                    partition_copy_block(first, block_size, dest_true,
                        dest_false, [results](std::size_t const i, T const&) {
                            return ((results >> i) & 1) != 0;
                        });
                }
            }
            return partition_copy_n(
                first, count, dest_true, dest_false, is_true);
        }

        constexpr std::size_t buffer_size = (std::max) (32 * lanes, block_size);

        std::array<T, buffer_size + lanes> buffer_true;
        std::array<T, buffer_size + lanes> buffer_false;
        T* const begin_true = buffer_true.data();
        T* const begin_false = buffer_false.data();
        T* end_true = begin_true;
        T* end_false = begin_false;

        // compresses the elements of a pack into the buffers
        auto const compress = [&](Pack const& pack, auto const& mask) {
            end_true =
                traits::vector_pack_compress_store_unsafe(pack, mask, end_true);
            end_false = traits::vector_pack_compress_store_unsafe(
                pack, !mask, end_false);
        };

        // Elements of 8 bytes: packs have few lanes, compressing them takes
        // longer than a loop with a branch on data whose results are easy to
        // predict. Blocks of almost equal results are copied in runs.
        if constexpr (sizeof(T) >= 8 && block_size % lanes == 0)
        {
            // (the predicate is called once for each pack)
            using mask_type = std::decay_t<decltype(HPX_INVOKE(
                pred, HPX_INVOKE(proj, std::declval<Pack const&>())))>;
            std::array<mask_type, block_size / lanes> masks;

            for (/**/; count >= block_size;
                first += block_size, count -= block_size)
            {
                std::uint64_t const results =
                    datapar_partition_copy_results<Pack>(first, pred, proj,
                        [&masks](std::size_t const i, auto const& mask) {
                            masks[i / lanes] = mask;
                        });
                if (!partition_copy_even_block<2>(first,
                        static_cast<std::size_t>(std::popcount(results)),
                        dest_true, dest_false, [results]() { return results; }))
                {
                    end_true = begin_true;
                    end_false = begin_false;
                    for (std::size_t i = 0; i != block_size; i += lanes)
                    {
                        T const* lanes_begin = first + i;
                        compress(traits::vector_pack_load<Pack, T>::unaligned(
                                     lanes_begin),
                            masks[i / lanes]);
                    }
                    dest_true = util::copy(begin_true, end_true, dest_true).out;
                    dest_false =
                        util::copy(begin_false, end_false, dest_false).out;
                }
            }
            end_true = begin_true;
            end_false = begin_false;
        }

        for (/**/; count >= lanes; first += lanes, count -= lanes)
        {
            Pack const pack =
                traits::vector_pack_load<Pack, T>::unaligned(first);
            compress(pack, HPX_INVOKE(pred, HPX_INVOKE(proj, pack)));

            if (end_true >= begin_true + buffer_size)
            {
                dest_true = util::copy(begin_true, end_true, dest_true).out;
                end_true = begin_true;
            }
            if (end_false >= begin_false + buffer_size)
            {
                dest_false = util::copy(begin_false, end_false, dest_false).out;
                end_false = begin_false;
            }
        }
        dest_true = util::copy(begin_true, end_true, dest_true).out;
        dest_false = util::copy(begin_false, end_false, dest_false).out;

        return partition_copy_n(first, count, dest_true, dest_false, is_true);
    }

    // Whether the kernel copies from Iter to OutIter1 and OutIter2: it applies,
    // and the outputs take the values it copies through buffers.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename OutIter1, typename OutIter2, typename Pred, typename Proj>
    constexpr bool datapar_partition_copy_writes() noexcept
    {
        if constexpr (datapar_partition_copy_applies<ExPolicy, Iter, Pred,
                          Proj>())
        {
            using value_type = std::iter_value_t<Iter>;
            return partition_copy_output_takes_values<value_type, OutIter1>() &&
                partition_copy_output_takes_values<value_type, OutIter2>();
        }
        else
        {
            return false;
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // The vectorpack policies run the default implementation without packs
    // where the kernel doesn't apply.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter1, typename OutIter2, typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_partition_copy_writes<ExPolicy, InIter, OutIter1, OutIter2,
                std::decay_t<Pred>, std::decay_t<Proj>>())
    hpx::tuple<InIter, OutIter1, OutIter2> hpx_invoke(
        sequential_partition_copy_t<ExPolicy>, InIter first, InIter last,
        OutIter1 dest_true, OutIter2 dest_false, Pred&& pred, Proj&& proj)
    {
        if constexpr (datapar_partition_copy_writes<ExPolicy, InIter, OutIter1,
                          OutIter2, std::decay_t<Pred>, std::decay_t<Proj>>())
        {
            using value_type = std::iter_value_t<InIter>;
            auto [end_true, end_false] = datapar_partition_copy_kernel<
                datapar_partition_copy_pack_t<ExPolicy, InIter>, value_type>(
                std::to_address(first), static_cast<std::size_t>(last - first),
                HPX_MOVE(dest_true), HPX_MOVE(dest_false),
                datapar_partition_copy_predicate<value_type,
                    std::decay_t<Proj>>(pred),
                hpx::traits::identity_projection_for(HPX_FORWARD(Proj, proj)));
            return hpx::make_tuple(
                HPX_MOVE(last), HPX_MOVE(end_true), HPX_MOVE(end_false));
        }
        else
        {
            return sequential_partition_copy<decltype(ExPolicy::to_non_simd())>(
                HPX_MOVE(first), HPX_MOVE(last), HPX_MOVE(dest_true),
                HPX_MOVE(dest_false), HPX_FORWARD(Pred, pred),
                HPX_FORWARD(Proj, proj));
        }
    }

    // Counts the elements of a part the predicate holds for, with packs under
    // the same conditions as the copy.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_partition_copy_applies<ExPolicy, FwdIter, Pred, Proj>())
    std::size_t hpx_invoke(sequential_partition_copy_t<ExPolicy>,
        FwdIter part_begin, std::size_t part_size, Pred& pred, Proj& proj)
    {
        if constexpr (datapar_partition_copy_applies<ExPolicy, FwdIter, Pred,
                          Proj>())
        {
            auto pack_pred =
                datapar_partition_copy_predicate<std::iter_value_t<FwdIter>,
                    Proj>(pred);
            datapar_kernel_projection_t<Proj> pack_proj =
                hpx::traits::identity_projection_for(proj);
            return static_cast<std::size_t>(
                sequential_count<datapar_kernel_policy_t<ExPolicy>>(
                    part_begin, part_size, pack_pred, pack_proj));
        }
        else
        {
            return sequential_partition_copy<decltype(ExPolicy::to_non_simd())>(
                part_begin, part_size, pred, proj);
        }
    }

    // The results of the predicate for the elements of a part are the flags of
    // copy_if. Only the vectorpack policies get here with a predicate that takes
    // packs, the others count with the overload above.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename FwdIter,
        typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy>)
    std::size_t hpx_invoke(sequential_partition_copy_t<ExPolicy>,
        FwdIter part_begin, std::size_t part_size, bool* results, Pred& pred,
        Proj& proj)
    {
        if constexpr (datapar_partition_copy_applies<ExPolicy, FwdIter, Pred,
                          Proj>())
        {
            return sequential_copy_if<ExPolicy>(
                hpx::util::zip_iterator<FwdIter, bool*>(part_begin, results),
                part_size, pred, proj);
        }
        else
        {
            return sequential_partition_copy<decltype(ExPolicy::to_non_simd())>(
                part_begin, part_size, results, pred, proj);
        }
    }

    // (see parts_call_with_packs) The first is for the copy, the second for
    // counting the elements of a part.
    template <typename ExPolicy, typename Iter, typename OutIter1,
        typename OutIter2, typename Pred, typename Proj>
        requires(datapar_partition_copy_writes<ExPolicy, Iter, OutIter1,
            OutIter2, Pred, Proj>())
    struct parts_call_with_packs<sequential_partition_copy_t<ExPolicy>, Iter,
        OutIter1, OutIter2, Pred, Proj> : std::true_type
    {
    };

    template <typename ExPolicy, typename Iter, typename Pred, typename Proj>
        requires(datapar_partition_copy_applies<ExPolicy, Iter, Pred, Proj>())
    struct parts_call_with_packs<sequential_partition_copy_t<ExPolicy>, Iter,
        Pred, Proj> : std::true_type
    {
    };
}    // namespace hpx::parallel::detail

#endif
