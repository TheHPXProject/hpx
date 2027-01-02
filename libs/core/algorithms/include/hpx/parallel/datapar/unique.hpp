//  Copyright (c) 2026 Mohammad Izaan
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/algorithms/detail/unique.hpp>
#include <hpx/parallel/datapar/iteration_factors.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <algorithm>
#include <array>
#include <iterator>
#include <memory>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    HPX_CXX_CORE_EXPORT template <typename Pred, typename Proj, typename Vector>
    inline constexpr bool is_unique_datapar_compatible_v =
        requires(Pred&& pred, Proj&& proj, Vector&& v) {
            requires !std::is_arithmetic_v<std::decay_t<decltype(HPX_INVOKE(
                pred, HPX_INVOKE(proj, v), HPX_INVOKE(proj, v)))>>;
            traits::all_of(
                HPX_INVOKE(pred, HPX_INVOKE(proj, v), HPX_INVOKE(proj, v)));
        };

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_unique
    {
        template <typename FwdIter, typename Sent, typename Pred, typename Proj>
        static FwdIter call(FwdIter first, Sent last, Pred&& pred, Proj&& proj)
        {
            if (first == last)
                return first;

            using value_type =
                typename std::iterator_traits<FwdIter>::value_type;
            using vector_type =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    value_type>;

            constexpr std::size_t num_lanes =
                traits::vector_pack_size_v<vector_type>;

            constexpr bool is_contiguous =
                std::contiguous_iterator<std::decay_t<FwdIter>> ||
                hpx::traits::is_contiguous_iterator_v<std::decay_t<FwdIter>>;

            constexpr bool can_vectorize = (num_lanes > 1) && is_contiguous &&
                is_unique_datapar_compatible_v<Pred, Proj, vector_type>;

            if constexpr (!can_vectorize)
            {
                using base_policy_type =
                    decltype(hpx::execution::experimental::to_non_simd(
                        std::declval<ExPolicy>()));
                return sequential_unique<base_policy_type>(first, last,
                    HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
            }
            else
            {
                auto const count =
                    static_cast<std::size_t>(detail::distance(first, last));
                if (count < 2)
                {
                    std::advance(first, count);
                    return first;
                }

                // The elements up to the first one equal to the one before
                // it stay where they are; find it (base[i]).
                value_type* const base = std::to_address(first);
                std::size_t i = 1;
                bool found = false;
                for (/**/; i + num_lanes <= count; i += num_lanes)
                {
                    value_type const* prev = base + i - 1;
                    value_type const* curr = base + i;
                    auto const msk = HPX_INVOKE(pred,
                        HPX_INVOKE(proj,
                            traits::vector_pack_load<vector_type,
                                value_type>::unaligned(prev)),
                        HPX_INVOKE(proj,
                            traits::vector_pack_load<vector_type,
                                value_type>::unaligned(curr)));
                    if (traits::any_of(msk))
                    {
                        i += static_cast<std::size_t>(
                            traits::find_first_of(msk));
                        found = true;
                        break;
                    }
                }
                if (!found)
                {
                    for (/**/; i != count; ++i)
                    {
                        if (HPX_INVOKE(pred, HPX_INVOKE(proj, base[i - 1]),
                                HPX_INVOKE(proj, base[i])))
                        {
                            break;
                        }
                    }
                    if (i == count)
                    {
                        std::advance(first, count);
                        return first;
                    }
                }

                // base[i] is dropped, so that dest stays before the
                // elements a pack compares: a pack's store (which may write
                // up to num_lanes elements, at most up to the element before
                // the last one of the pack) leaves the element before the
                // next pack, which the next pack compares with, unchanged.
                value_type* dest = base + i;
                for (++i; i + num_lanes <= count; i += num_lanes)
                {
                    value_type const* prev = base + i - 1;
                    value_type const* curr = base + i;
                    auto const v_curr = traits::vector_pack_load<vector_type,
                        value_type>::unaligned(curr);
                    auto const msk = HPX_INVOKE(pred,
                        HPX_INVOKE(proj,
                            traits::vector_pack_load<vector_type,
                                value_type>::unaligned(prev)),
                        HPX_INVOKE(proj, v_curr));
                    dest = traits::vector_pack_compress_store_unsafe(
                        v_curr, !msk, dest);
                }

                for (/**/; i != count; ++i)
                {
                    if (!HPX_INVOKE(pred, HPX_INVOKE(proj, base[i - 1]),
                            HPX_INVOKE(proj, base[i])))
                    {
                        *dest++ = base[i];
                    }
                }

                std::advance(first, dest - base);
                return first;
            }
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // The kernels of unique_copy compare each element with the one before
    // it, a pack at a time, and copy the elements that differ from it. The
    // whole range and the parts of the parallel unique_copy (the elements
    // after a given one, see sequential_unique_copy_t) use the same kernels,
    // so that the count of a part (step 1 of the scan) and its copy (step 3)
    // agree.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_unique_copy
    {
        template <typename InIter, typename Pred, typename Proj>
        static constexpr std::size_t lanes() noexcept
        {
            using value_type = std::iter_value_t<InIter>;
            using vector_type =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    value_type>;
            return traits::vector_pack_size_v<vector_type>;
        }

        template <typename InIter, typename Pred, typename Proj>
        static constexpr bool can_vectorize() noexcept
        {
            using value_type = std::iter_value_t<InIter>;
            using vector_type =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    value_type>;

            constexpr bool is_contiguous =
                std::contiguous_iterator<std::decay_t<InIter>> ||
                hpx::traits::is_contiguous_iterator_v<std::decay_t<InIter>>;

            return (lanes<InIter, Pred, Proj>() > 1) && is_contiguous &&
                is_unique_datapar_compatible_v<Pred, Proj, vector_type>;
        }

        using base_policy_type =
            decltype(hpx::execution::experimental::to_non_simd(
                std::declval<ExPolicy>()));

        // Copies the count elements after prev that differ from the element
        // before them to dest.
        template <typename InIter, typename OutIter, typename Pred,
            typename Proj>
        static OutIter copy_after(InIter prev, std::size_t count, OutIter dest,
            Pred& pred, Proj& proj)
        {
            using value_type = std::iter_value_t<InIter>;
            constexpr std::size_t num_lanes = lanes<InIter, Pred, Proj>();
            using vector_type =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    value_type>;

            // The kept elements of the packs are compressed into a buffer
            // (with stores that may write up to num_lanes elements), which is
            // copied to dest whenever it fills up: dest may not have room for
            // more than the elements unique_copy copies.
            constexpr std::size_t buffer_size = 32 * num_lanes;
            std::array<value_type, buffer_size + num_lanes> buffer;
            value_type* const buffer_begin = buffer.data();
            value_type* filled = buffer_begin;

            value_type const* const base = std::to_address(prev);
            std::size_t i = 0;
            for (/**/; i + num_lanes <= count; i += num_lanes)
            {
                value_type const* v_prev = base + i;
                value_type const* curr = base + i + 1;
                auto const v_curr = traits::vector_pack_load<vector_type,
                    value_type>::unaligned(curr);
                auto const msk = HPX_INVOKE(pred,
                    HPX_INVOKE(proj,
                        traits::vector_pack_load<vector_type,
                            value_type>::unaligned(v_prev)),
                    HPX_INVOKE(proj, v_curr));
                filled = traits::vector_pack_compress_store_unsafe(
                    v_curr, !msk, filled);
                if (filled >= buffer_begin + buffer_size)
                {
                    dest = std::copy(buffer_begin, filled, dest);
                    filled = buffer_begin;
                }
            }
            dest = std::copy(buffer_begin, filled, dest);

            for (/**/; i != count; ++i)
            {
                if (!HPX_INVOKE(pred, HPX_INVOKE(proj, base[i]),
                        HPX_INVOKE(proj, base[i + 1])))
                {
                    *dest++ = base[i + 1];
                }
            }
            return dest;
        }

        // The number of the count elements after prev that differ from the
        // element before them.
        template <typename InIter, typename Pred, typename Proj>
        static std::size_t count_after(
            InIter prev, std::size_t count, Pred& pred, Proj& proj)
        {
            using value_type = std::iter_value_t<InIter>;
            constexpr std::size_t num_lanes = lanes<InIter, Pred, Proj>();
            using vector_type =
                traits::datapar_pack_t<traits::policy_datapar_packs_t<ExPolicy>,
                    value_type>;

            std::size_t result = 0;
            InIter first = std::next(prev);
            while (count >= num_lanes)
            {
                auto v_prev = traits::vector_pack_load<vector_type,
                    value_type>::unaligned(prev);
                auto v_curr = traits::vector_pack_load<vector_type,
                    value_type>::unaligned(first);

                result += num_lanes -
                    traits::count_bits(HPX_INVOKE(pred,
                        HPX_INVOKE(proj, v_prev), HPX_INVOKE(proj, v_curr)));

                std::advance(first, num_lanes);
                std::advance(prev, num_lanes);
                count -= num_lanes;
            }

            for (/**/; count != 0; --count)
            {
                if (!HPX_INVOKE(pred, HPX_INVOKE(proj, *prev),
                        HPX_INVOKE(proj, *first)))
                {
                    ++result;
                }
                prev = first++;
            }
            return result;
        }

        template <typename InIter, typename Sent, typename OutIter,
            typename Pred, typename Proj, typename IsForwardIter>
        static util::in_out_result<InIter, OutIter> call(InIter first,
            Sent last, OutIter dest, Pred&& pred, Proj&& proj, IsForwardIter)
        {
            if constexpr (!can_vectorize<InIter, Pred, Proj>())
            {
                return sequential_unique_copy<base_policy_type>(first, last,
                    dest, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj),
                    IsForwardIter{});
            }
            else
            {
                if (first == last)
                {
                    return util::in_out_result<InIter, OutIter>{
                        HPX_MOVE(first), HPX_MOVE(dest)};
                }

                *dest++ = *first;

                auto const count =
                    static_cast<std::size_t>(detail::distance(first, last));
                dest = copy_after(first, count - 1, dest, pred, proj);

                std::advance(first, count);
                return util::in_out_result<InIter, OutIter>{
                    HPX_MOVE(first), HPX_MOVE(dest)};
            }
        }

        // the parts of the parallel unique_copy
        template <typename InIter, typename Pred, typename Proj>
        static std::size_t call(
            InIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
        {
            if constexpr (!can_vectorize<InIter, Pred, Proj>())
            {
                return sequential_unique_copy<base_policy_type>(part_begin,
                    part_size, HPX_FORWARD(Pred, pred),
                    HPX_FORWARD(Proj, proj));
            }
            else
            {
                return count_after(part_begin, part_size, pred, proj);
            }
        }

        template <typename InIter, typename OutIter, typename Pred,
            typename Proj>
        static OutIter call(InIter part_begin, std::size_t part_size,
            OutIter dest, Pred&& pred, Proj&& proj)
        {
            if constexpr (!can_vectorize<InIter, Pred, Proj>())
            {
                return sequential_unique_copy<base_policy_type>(part_begin,
                    part_size, dest, HPX_FORWARD(Pred, pred),
                    HPX_FORWARD(Proj, proj));
            }
            else
            {
                return copy_after(part_begin, part_size, dest, pred, proj);
            }
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Whether unique and unique_copy called with ExPolicy, one of the
    // policies other than the vectorpack ones, on a range of Iter run the
    // datapar kernels with datapar_kernel_policy_t<ExPolicy>, comparing with
    // hpx::parallel::detail::equal_to instead of calling the predicate. This
    // is the case where the backend has fast pack operations
    // (datapar_policy_takes_kernel_v), for contiguous ranges of value types it
    // puts into packs (datapar_kernel_value_type_v) that aren't volatile, a
    // predicate known to compare with == and an identity projection.
    //
    // The kernels compare each element with the one before it, the scalar
    // loops with the last element they keep. That gives the same result for
    // ==: an element the loops drop is equal to the last element they keep,
    // so the one after it compares the same with either (== is transitive,
    // also for floating point: NaN is equal to nothing, -0.0 is equal to
    // +0.0 and to nothing else). Both keep the first element of each run of
    // equal elements (-0.0 of -0.0, +0.0). The kernels also apply to the
    // parts of the parallel algorithms (the elements after a given one).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Pred, typename Proj>
    constexpr bool datapar_unique_applies() noexcept
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<Iter>>> &&
                datapar_kernel_value_type_v<value_type,
                    traits::policy_datapar_backend_t<ExPolicy>> &&
                datapar_equality_v<Pred, value_type> &&
                datapar_identity_v<Proj>)
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<traits::datapar_pack_t<
                                  datapar_native_packs_t<ExPolicy>,
                                  value_type>>)
                {
                    // (the kernels must run, see datapar_equality_applies)
                    return util::detail::iterator_datapar_compatible_v<Iter,
                               traits::policy_datapar_backend_t<ExPolicy>> &&
                        datapar_unique_copy<datapar_kernel_policy_t<
                            ExPolicy>>::template can_vectorize<Iter,
                            hpx::parallel::detail::equal_to, hpx::identity>();
                }
            }
        }
        return false;
    }

    // unique moves the elements it keeps, its kernel would bypass an iter_move
    // of the iterators (unique_copy copies them).
    template <typename ExPolicy, typename Iter, typename Pred, typename Proj>
    inline constexpr bool datapar_unique_in_place_applies_v =
        !hpx::traits::has_custom_iter_move_v<Iter> &&
        datapar_unique_applies<ExPolicy, Iter, Pred, Proj>();

    ///////////////////////////////////////////////////////////////////////////
    // The vectorpack policies take the kernels where the iterator allows it,
    // the others where datapar_unique_applies accepts the call, with
    // datapar_kernel_policy_t<ExPolicy> and hpx::parallel::detail::equal_to.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_unique_in_place_applies_v<ExPolicy, InIter, Pred, Proj>)
    constexpr InIter hpx_invoke(sequential_unique_t<ExPolicy>, InIter first,
        Sent last, Pred&& pred, Proj&& proj)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_unique<datapar_kernel_policy_t<ExPolicy>>::call(
                first, last, hpx::parallel::detail::equal_to{},
                hpx::identity_v);
        }
        else if constexpr (
            hpx::parallel::util::detail::iterator_datapar_compatible<InIter,
                traits::policy_datapar_backend_t<ExPolicy>>::value &&
            hpx::traits::is_contiguous_iterator_v<InIter> &&
            !hpx::traits::has_custom_iter_move_v<InIter>)
        {
            return datapar_unique<ExPolicy>::call(
                first, last, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_unique<base_policy_type>(
                first, last, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
    }

    // Whether the vectorpack policy ExPolicy runs the kernels of unique_copy
    // for a range of InIter (they fall back to the scalar loops for
    // predicates that don't accept packs).
    template <typename ExPolicy, typename InIter>
    inline constexpr bool datapar_unique_copy_iterator_v =
        hpx::parallel::util::detail::iterator_datapar_compatible<InIter,
            traits::policy_datapar_backend_t<ExPolicy>>::value &&
        hpx::traits::is_contiguous_iterator_v<InIter>;

    // As for unique (see above).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Sent, typename OutIter, typename Pred, typename Proj,
        typename IsForwardIter>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_unique_applies<ExPolicy, InIter, Pred, Proj>())
    constexpr util::in_out_result<InIter, OutIter> hpx_invoke(
        sequential_unique_copy_t<ExPolicy>, InIter first, Sent last,
        OutIter dest, Pred&& pred, Proj&& proj, IsForwardIter is_fwd)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_unique_copy<datapar_kernel_policy_t<ExPolicy>>::call(
                first, last, dest, hpx::parallel::detail::equal_to{},
                hpx::identity_v, is_fwd);
        }
        else if constexpr (datapar_unique_copy_iterator_v<ExPolicy, InIter>)
        {
            return datapar_unique_copy<ExPolicy>::call(first, last, dest,
                HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj), is_fwd);
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_unique_copy<base_policy_type>(first, last, dest,
                HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj), is_fwd);
        }
    }

    // Where the parts take the kernel, an iteration has the kernel's cost
    // (iteration_factors::unique_kernel) instead of that of the element-wise
    // loop (iteration_factors::unique; see parts_iteration_cost); for
    // unique and for the parts of unique_copy.
    template <typename ExPolicy, typename InIter, typename Pred, typename Proj>
        requires(
            datapar_unique_in_place_applies_v<ExPolicy, InIter, Pred, Proj>)
    struct parts_iteration_cost<sequential_unique_t<ExPolicy>, InIter, Pred,
        Proj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::unique_kernel;
    };

    template <typename ExPolicy, typename InIter, typename Pred, typename Proj>
        requires(datapar_unique_applies<ExPolicy, InIter, Pred, Proj>())
    struct parts_iteration_cost<sequential_unique_copy_t<ExPolicy>, InIter,
        Pred, Proj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::unique_kernel;
    };

    // The parts of the parallel unique_copy (see sequential_unique_copy_t):
    // counting the elements a part copies (step 1 of the scan) and copying
    // them (step 3). Both take the kernels under the same conditions.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_unique_applies<ExPolicy, InIter, Pred, Proj>())
    std::size_t hpx_invoke(sequential_unique_copy_t<ExPolicy>,
        InIter part_begin, std::size_t part_size, Pred&& pred, Proj&& proj)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_unique_copy<datapar_kernel_policy_t<ExPolicy>>::call(
                part_begin, part_size, hpx::parallel::detail::equal_to{},
                hpx::identity_v);
        }
        else if constexpr (datapar_unique_copy_iterator_v<ExPolicy, InIter>)
        {
            return datapar_unique_copy<ExPolicy>::call(part_begin, part_size,
                HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_unique_copy<base_policy_type>(part_begin,
                part_size, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename InIter,
        typename OutIter, typename Pred, typename Proj>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_unique_applies<ExPolicy, InIter, Pred, Proj>())
    OutIter hpx_invoke(sequential_unique_copy_t<ExPolicy>, InIter part_begin,
        std::size_t part_size, OutIter dest, Pred&& pred, Proj&& proj)
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_unique_copy<datapar_kernel_policy_t<ExPolicy>>::call(
                part_begin, part_size, dest, hpx::parallel::detail::equal_to{},
                hpx::identity_v);
        }
        else if constexpr (datapar_unique_copy_iterator_v<ExPolicy, InIter>)
        {
            return datapar_unique_copy<ExPolicy>::call(part_begin, part_size,
                dest, HPX_FORWARD(Pred, pred), HPX_FORWARD(Proj, proj));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_unique_copy<base_policy_type>(part_begin,
                part_size, dest, HPX_FORWARD(Pred, pred),
                HPX_FORWARD(Proj, proj));
        }
    }
}    // namespace hpx::parallel::detail

#endif
