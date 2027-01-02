//  Copyright (c) 2026 Mohammad Izaan
//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/execution/traits/is_execution_policy.hpp>
#include <hpx/modules/execution.hpp>
#include <hpx/modules/executors.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/distance.hpp>
#include <hpx/parallel/algorithms/detail/is_heap.hpp>
#include <hpx/parallel/algorithms/detail/task_size_argument.hpp>
#include <hpx/parallel/datapar/iteration_factors.hpp>
#include <hpx/parallel/datapar/iterator_helpers.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/util/cancellation_token.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <iterator>
#include <type_traits>
#include <utility>
#endif

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // The packs the kernel of is_heap and is_heap_until compares for ExPolicy
    // (the policy itself for the vectorpack policies, to_simd(policy) for the
    // others).
    template <typename ExPolicy, typename T>
    using datapar_is_heap_pack_t =
        traits::datapar_pack_t<datapar_kernel_packs_t<ExPolicy>, T>;

    // Whether the kernel runs for a call with ExPolicy on a range of Iter
    // ordered by Comp (after Proj): comparators known to order the value
    // type with < or > and identity projections (datapar_order_range),
    // compared with hpx::parallel::detail::less or greater, on random access
    // ranges, with packs of an even number of lanes (two children share a
    // parent), where the backend of the packs doubles the parents with a
    // shuffle (has_fast_interleave: without one, the kernel is slower than
    // the scalar loop). The vectorpack policies take it wherever this
    // holds, the others where the backend has fast pack operations
    // (datapar_policy_takes_kernel_v).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Comp, typename Proj>
    constexpr bool datapar_is_heap_applies() noexcept
    {
        if constexpr (datapar_order_range<
                          traits::policy_datapar_backend_t<ExPolicy>, Iter,
                          Comp, Proj>() &&
            std::random_access_iterator<Iter>)
        {
            using pack_type =
                datapar_is_heap_pack_t<ExPolicy, std::iter_value_t<Iter>>;
            constexpr std::size_t size = traits::vector_pack_size_v<pack_type>;
            if constexpr (traits::datapar_backend_traits<
                              traits::policy_datapar_backend_t<ExPolicy>>::
                              has_fast_interleave &&
                size > 1 && size % 2 == 0)
            {
                return datapar_policy_takes_kernel_v<ExPolicy>;
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct datapar_is_heap_until
    {
        // The position of the first child in [it, it + count) that is ordered
        // before its parent, or count. The element at it has the index
        // base_idx + 1 in the range starting at first, so the parent of the
        // element at it + i is first + (base_idx + i) / 2. stopped(i) is
        // asked before each pack and each element after the first at it + i:
        // where it gives true, find returns count without looking further.
        template <typename Iter, typename Comp, typename Stopped>
        HPX_HOST_DEVICE HPX_FORCEINLINE static std::size_t find(Iter first,
            std::size_t const base_idx, Iter it, std::size_t const count,
            Comp& comp, Stopped&& stopped)
        {
            using value_type = std::iter_value_t<Iter>;
            using V = datapar_is_heap_pack_t<ExPolicy, value_type>;
            constexpr std::size_t size = traits::vector_pack_size_v<V>;

            std::size_t pos = 0;

            // the lanes of a pack start at an even index, so that the pairs
            // of lanes holding the children of one parent are aligned
            if ((base_idx & 1) != 0 && count != 0)
            {
                if (HPX_INVOKE(comp, *(first + base_idx / 2), *it))
                {
                    return 0;
                }
                ++pos;
            }

            for (/* */; count - pos >= size; pos += size)
            {
                if (stopped(pos))
                {
                    return count;
                }

                // the parents of the pack's children: size / 2 elements,
                // each twice (the parents of the following size / 2 children
                // are loaded too, but not used)
                Iter parent = first + (base_idx + pos) / 2;
                Iter child = it + pos;
                V const parents =
                    traits::vector_pack_load<V, value_type>::unaligned(parent);
                V const doubled =
                    traits::vector_pack_interleave_low(parents, parents);
                V const children =
                    traits::vector_pack_load<V, value_type>::unaligned(child);

                auto const found = HPX_INVOKE(comp, doubled, children);
                if (traits::any_of(found))
                {
                    return pos +
                        static_cast<std::size_t>(traits::find_first_of(found));
                }
            }

            for (/* */; pos != count; ++pos)
            {
                if (stopped(pos))
                {
                    return count;
                }

                if (HPX_INVOKE(
                        comp, *(first + (base_idx + pos) / 2), *(it + pos)))
                {
                    return pos;
                }
            }
            return count;
        }

        template <typename Iter, typename Sent, typename Comp>
        HPX_HOST_DEVICE HPX_FORCEINLINE static Iter call(
            Iter first, Sent last, Comp&& comp)
        {
            auto const count = static_cast<std::size_t>(
                hpx::parallel::detail::distance(first, last));
            if (count <= 1)
            {
                return first + count;
            }

            Iter const second = first + 1;
            return second +
                find(first, 0, second, count - 1, comp,
                    [](std::size_t) { return false; });
        }

        // the part of the parallel algorithm: cancels tok at the first child
        // that is ordered before its parent, stops where an earlier one
        // cancelled it
        template <typename Iter, typename Token, typename Comp>
        HPX_HOST_DEVICE HPX_FORCEINLINE static void call(Iter first,
            std::size_t base_idx, Iter it, std::size_t part_size, Token& tok,
            Comp&& comp)
        {
            if (tok.was_cancelled(base_idx))
                return;

            std::size_t const pos = find(
                first, base_idx, it, part_size, comp, [&](std::size_t const i) {
                    return tok.was_cancelled(base_idx + i);
                });
            if (pos != part_size)
                tok.cancel(base_idx + pos);
        }
    };

    ///////////////////////////////////////////////////////////////////////////
    // Where the parts take the kernel, an iteration has the kernel's cost
    // (iteration_factors::is_heap_kernel) instead of that of the
    // element-wise loop (iteration_factors::is_heap; see
    // parts_iteration_cost); for is_heap and is_heap_until.
    template <typename ExPolicy, typename Iter, typename Comp, typename Proj>
        requires(datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>())
    struct parts_iteration_cost<sequential_is_heap_until_t<ExPolicy>, Iter,
        Comp, Proj>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::is_heap_kernel;
    };

    ///////////////////////////////////////////////////////////////////////////
    // The vectorpack policies run the kernel where datapar_is_heap_applies
    // allows it, the other policies with to_simd(policy) where it accepts the
    // call; both compare with hpx::parallel::detail::less or greater instead
    // of calling the comparator (see datapar/known_operations.hpp).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename Comp, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>() &&
                std::sized_sentinel_for<Sent, Iter>) )
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(
        sequential_is_heap_until_t<ExPolicy>, Iter first, Sent last,
        Comp&& comp, Proj&& proj = Proj())
    {
        if constexpr (datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>() &&
            std::sized_sentinel_for<Sent, Iter>)
        {
            return datapar_is_heap_until<
                datapar_kernel_policy_t<ExPolicy>>::call(first, last,
                datapar_order_comparator_of<std::iter_value_t<Iter>>(
                    HPX_FORWARD(Comp, comp)));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_heap_until<base_policy_type>(
                first, last, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename Comp, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_is_heap_until_t<ExPolicy>, Iter first, std::size_t base_idx,
        Iter it, std::size_t part_size, Token& tok, Comp&& comp,
        Proj&& proj = Proj())
    {
        if constexpr (datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>())
        {
            datapar_is_heap_until<datapar_kernel_policy_t<ExPolicy>>::call(
                first, base_idx, it, part_size, tok,
                datapar_order_comparator_of<std::iter_value_t<Iter>>(
                    HPX_FORWARD(Comp, comp)));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            sequential_is_heap_until<base_policy_type>(first, base_idx, it,
                part_size, tok, HPX_FORWARD(Comp, comp),
                HPX_FORWARD(Proj, proj));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename Comp, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            (datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>() &&
                std::sized_sentinel_for<Sent, Iter>) )
    HPX_HOST_DEVICE HPX_FORCEINLINE bool hpx_invoke(
        sequential_is_heap_t<ExPolicy>, Iter first, Sent last, Comp&& comp,
        Proj&& proj = Proj())
    {
        if constexpr (datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>() &&
            std::sized_sentinel_for<Sent, Iter>)
        {
            return datapar_is_heap_until<
                       datapar_kernel_policy_t<ExPolicy>>::call(first, last,
                       datapar_order_comparator_of<std::iter_value_t<Iter>>(
                           HPX_FORWARD(Comp, comp))) == last;
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            return sequential_is_heap<base_policy_type>(
                first, last, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Token, typename Comp, typename Proj = hpx::identity>
        requires(hpx::is_vectorpack_execution_policy_v<ExPolicy> ||
            datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>())
    HPX_HOST_DEVICE HPX_FORCEINLINE void hpx_invoke(
        sequential_is_heap_t<ExPolicy>, Iter first, std::size_t base_idx,
        Iter it, std::size_t part_size, Token& tok, Comp&& comp,
        Proj&& proj = Proj())
    {
        if constexpr (datapar_is_heap_applies<ExPolicy, Iter, Comp, Proj>())
        {
            datapar_is_heap_until<datapar_kernel_policy_t<ExPolicy>>::call(
                first, base_idx, it, part_size, tok,
                datapar_order_comparator_of<std::iter_value_t<Iter>>(
                    HPX_FORWARD(Comp, comp)));
        }
        else
        {
            using base_policy_type =
                decltype(hpx::execution::experimental::to_non_simd(
                    std::declval<ExPolicy>()));
            sequential_is_heap<base_policy_type>(first, base_idx, it, part_size,
                tok, HPX_FORWARD(Comp, comp), HPX_FORWARD(Proj, proj));
        }
    }
}    // namespace hpx::parallel::detail

#endif
