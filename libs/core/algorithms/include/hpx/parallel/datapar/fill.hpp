//  Copyright (c) 2021 Srinivas Yadav
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/iterator_support.hpp>
#include <hpx/modules/threading_base.hpp>
#include <hpx/parallel/algorithms/detail/fill.hpp>
#include <hpx/parallel/datapar/handle_local_exceptions.hpp>
#include <hpx/parallel/datapar/known_operations.hpp>
#include <hpx/parallel/datapar/loop.hpp>
#include <hpx/parallel/util/detail/elements_per_task_size.hpp>
#include <hpx/parallel/util/result_types.hpp>

#include <cstddef>
#include <iterator>
#include <type_traits>
#include <utility>

namespace hpx::parallel::detail {

    ///////////////////////////////////////////////////////////////////////////
    // Whether fill and fill_n called with ExPolicy, one of the policies other
    // than the vectorpack ones, store a value of type T into a range of Iter
    // with the datapar kernel and datapar_kernel_policy_t<ExPolicy> (memset
    // still goes first): where the backend has fast pack operations
    // (datapar_policy_takes_kernel_v), for contiguous ranges of value types
    // it puts into packs (datapar_kernel_value_type_v) that aren't volatile,
    // and for values that the assignment converts as a static_cast does. The
    // kernel stores the converted value, the same as the element-wise
    // assignment.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T>
    constexpr bool datapar_fill_applies() noexcept
    {
        if constexpr (!hpx::is_vectorpack_execution_policy_v<
                          std::decay_t<ExPolicy>> &&
            datapar_policy_takes_kernel_v<ExPolicy> &&
            hpx::traits::is_contiguous_iterator_v<Iter>)
        {
            using value_type = std::iter_value_t<Iter>;
            using fill_type = std::remove_cvref_t<T>;
            if constexpr (!std::is_volatile_v<std::remove_reference_t<
                              std::iter_reference_t<Iter>>> &&
                datapar_kernel_value_type_v<value_type> &&
                (std::is_arithmetic_v<fill_type> ||
                    std::is_same_v<fill_type, value_type>) )
            {
                // (nested, the packs are named only for value types the
                // backend puts into packs)
                if constexpr (traits::is_vector_pack_v<
                                  traits::vector_pack_type_t<value_type, 0>>)
                {
                    return util::detail::iterator_datapar_compatible_v<Iter>;
                }
            }
        }
        return false;
    }

    ///////////////////////////////////////////////////////////////////////////
    HPX_CXX_CORE_EXPORT struct datapar_fill
    {
        template <typename ExPolicy, typename Iter, typename Sent, typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE static typename std::enable_if<
            util::detail::iterator_datapar_compatible_v<Iter>, Iter>::type
        call(ExPolicy&&, Iter first, Sent last, T const& val)
        {
            return hpx::parallel::util::loop_ind<std::decay_t<ExPolicy>>(
                first, last, [&val](auto&& v) { v = val; });
        }
    };

    HPX_CXX_CORE_EXPORT struct datapar_fill_n
    {
        template <typename ExPolicy, typename Iter, typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE static typename std::enable_if<
            util::detail::iterator_datapar_compatible_v<Iter>, Iter>::type
        call(ExPolicy&&, Iter first, std::size_t count, T const& val)
        {
            return hpx::parallel::util::loop_n_ind<std::decay_t<ExPolicy>>(
                first, count, [&val](auto&& v) { v = val; });
        }
    };

    // The vectorpack policies take the kernel where the iterator allows it,
    // the others where datapar_fill_applies accepts the call and the size of
    // the range is known, with datapar_kernel_policy_t<ExPolicy> and the
    // value converted to the element type. memset goes first, where it can
    // store the value.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter,
        typename Sent, typename T>
        requires((hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
                     hpx::parallel::util::detail::iterator_datapar_compatible<
                         Iter>::value) ||
            (datapar_fill_applies<ExPolicy, Iter, T>() &&
                std::sized_sentinel_for<Sent, Iter>) )
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(sequential_fill_t,
        ExPolicy&& policy, Iter first, Sent last, T const& value)
    {
        // memset where it can store the value (see fill_memset)
        if (fill_memset(first, last, value))
        {
            return std::ranges::next(first, last);
        }

        if constexpr (hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_fill::call(
                HPX_FORWARD(ExPolicy, policy), first, last, value);
        }
        else
        {
            // (as fill_n, the end of the range may be a sentinel)
            return datapar_fill_n::call(
                hpx::execution::experimental::to_simd(policy), first,
                static_cast<std::size_t>(last - first),
                static_cast<std::iter_value_t<Iter>>(value));
        }
    }

    ///////////////////////////////////////////////////////////////////////////
    // As for fill (see above).
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename Iter, typename T>
        requires((hpx::is_vectorpack_execution_policy_v<ExPolicy> &&
                     parallel::util::detail::iterator_datapar_compatible<
                         Iter>::value) ||
            datapar_fill_applies<ExPolicy, Iter, T>())
    HPX_HOST_DEVICE HPX_FORCEINLINE Iter hpx_invoke(sequential_fill_n_t,
        ExPolicy&& policy, Iter first, std::size_t count, T const& value)
    {
        // memset where it can store the value (see fill_n_memset)
        if (fill_n_memset(first, count, value))
        {
            return std::next(
                first, static_cast<std::iter_difference_t<Iter>>(count));
        }

        if constexpr (hpx::is_vectorpack_execution_policy_v<ExPolicy>)
        {
            return datapar_fill_n::call(
                HPX_FORWARD(ExPolicy, policy), first, count, value);
        }
        else
        {
            return datapar_fill_n::call(
                hpx::execution::experimental::to_simd(policy), first, count,
                static_cast<std::iter_value_t<Iter>>(value));
        }
    }
}    // namespace hpx::parallel::detail

// A call of the loop body of the parallel fill and fill_n with a policy that
// takes the datapar kernel (see datapar_fill_applies) stores a pack of the
// kernel's policy, as the vectorpack policies do (see
// policy_elements_per_call), in the time of its size: an element-wise store
// takes a nanosecond per pack. (A value memset stores has a time per element
// instead, see get_fill_task_size.)
template <typename ExPolicy, typename Iter, typename P, typename T>
    requires(hpx::parallel::detail::datapar_fill_applies<ExPolicy, Iter,
        std::decay_t<T const&>>())
struct hpx::parallel::util::detail::elements_per_call<ExPolicy, Iter,
    hpx::parallel::detail::fill_n_iteration<P, T>>
{
    [[nodiscard]] static constexpr std::size_t call(
        hpx::parallel::detail::fill_n_iteration<P, T> const&,
        hpx::threads::task_size const size) noexcept
    {
        return policy_elements_per_call<
            hpx::parallel::detail::datapar_kernel_policy_t<ExPolicy>,
            Iter>::call(size);
    }
};

#endif
