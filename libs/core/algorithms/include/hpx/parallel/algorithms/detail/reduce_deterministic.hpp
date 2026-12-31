//  Copyright (c) 2024 Shreyas Atre
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/rfa.hpp>

#include <cstddef>
#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <utility>
#endif

namespace hpx::parallel::detail {

    // Adds up init and the elements from first on, until at_end(first). The
    // result is normalized (see add_until).
    //
    // The accumulator rounds each element to a multiple of 2^-144 (float) or
    // 2^-1055 (double) at best: smaller denormal numbers are lost.
    HPX_CXX_CORE_EXPORT template <typename Iter, typename AtEnd, typename T>
    HPX_HOST_DEVICE
        HPX_FORCEINLINE constexpr rfa::reproducible_floating_accumulator<T>
        deterministic_sum(Iter first, AtEnd at_end, T const init)
    {
        rfa::reproducible_floating_accumulator<T> sum;
        sum.zero();
        sum += init;
        sum.add_until(first, at_end);
        return sum;
    }

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_reduce_deterministic_t final
    {
        // The operation isn't called: the elements are always added up.
        template <typename InIterB, typename InIterE, typename T,
            typename Reduce>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr T operator()(
            InIterB first, InIterE last, T init, Reduce&&) const
        {
            /// TODO: Put constraint on Reduce to be a binary plus operator
            return detail::deterministic_sum(
                first, [&](InIterB const& it) { return it == last; }, init)
                .conv();
        }
    };

    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_reduce_deterministic_rfa_t final
    {
        // the accumulator of init and the given number of elements
        template <typename InIterB, typename T>
        HPX_HOST_DEVICE
            HPX_FORCEINLINE constexpr rfa::reproducible_floating_accumulator<T>
            operator()(InIterB first, std::size_t count, T init) const
        {
            return detail::deterministic_sum(
                first, [&](InIterB const&) { return count-- == 0; }, init);
        }
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_reduce_deterministic_t<ExPolicy>
        sequential_reduce_deterministic =
            sequential_reduce_deterministic_t<ExPolicy>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_reduce_deterministic(
        Args&&... args)
    {
        return sequential_reduce_deterministic_t<ExPolicy>{}(
            std::forward<Args>(args)...);
    }
#endif

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_reduce_deterministic_rfa_t<ExPolicy>
        sequential_reduce_deterministic_rfa =
            sequential_reduce_deterministic_rfa_t<ExPolicy>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_reduce_deterministic_rfa(
        Args&&... args)
    {
        return sequential_reduce_deterministic_rfa_t<ExPolicy>{}(
            std::forward<Args>(args)...);
    }
#endif
}    // namespace hpx::parallel::detail
