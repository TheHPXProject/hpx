//  Copyright (c) 2024 Shreyas Atre
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/functional.hpp>
#include <hpx/modules/type_support.hpp>
#include <hpx/parallel/algorithms/detail/policy_kind.hpp>
#include <hpx/parallel/algorithms/detail/rfa.hpp>
#include <hpx/parallel/algorithms/detail/tag_dispatch.hpp>
#include <hpx/parallel/algorithms/iteration_factors.hpp>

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

    // The sequential dispatch point of reduce_deterministic, a template on the
    // kind of the policy only (see policy_kind_t): it gives the accumulator of
    // init and the elements of a range, given by its end or by its number of
    // elements.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    struct sequential_reduce_deterministic_t final
      : hpx::detail::tag_dispatch<sequential_reduce_deterministic_t<ExPolicy>,
            hpx::detail::no_base>
    {
        template <typename InIterB, typename InIterE, typename T>
        static constexpr rfa::reproducible_floating_accumulator<T>
        invoke_default(InIterB first, InIterE last, T init)
        {
            return detail::deterministic_sum(
                first, [&](InIterB const& it) { return it == last; }, init);
        }

        template <typename InIterB, typename T>
        static constexpr rfa::reproducible_floating_accumulator<T>
        invoke_default(InIterB first, std::size_t count, T init)
        {
            return detail::deterministic_sum(
                first, [&](InIterB const&) { return count-- == 0; }, init);
        }
    };

    // The cost of an iteration of the loop above (see parts_iteration_cost).
    template <typename Kind, typename Iter, typename T>
    struct parts_iteration_cost<sequential_reduce_deterministic_t<Kind>, Iter,
        T>
    {
        static constexpr iteration_factors::iteration_cost value =
            iteration_factors::reduce_deterministic;
    };

#if !defined(HPX_COMPUTE_DEVICE_CODE)
    HPX_CXX_CORE_EXPORT template <typename ExPolicy>
    inline constexpr sequential_reduce_deterministic_t<policy_kind_t<ExPolicy>>
        sequential_reduce_deterministic =
            sequential_reduce_deterministic_t<policy_kind_t<ExPolicy>>{};
#else
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename... Args>
    HPX_HOST_DEVICE HPX_FORCEINLINE auto sequential_reduce_deterministic(
        Args&&... args)
    {
        return sequential_reduce_deterministic_t<policy_kind_t<ExPolicy>>{}(
            std::forward<Args>(args)...);
    }
#endif

    // The iterations of a chunk of a parallel reduce_deterministic: a
    // named type, as the ones of the other algorithms.
    HPX_CXX_CORE_EXPORT template <typename ExPolicy, typename T>
    struct reduce_deterministic_iteration
    {
        template <typename Iter>
        HPX_HOST_DEVICE
            HPX_FORCEINLINE constexpr rfa::reproducible_floating_accumulator<T>
            operator()(Iter part_begin, std::size_t part_size) const
        {
            return detail::sequential_reduce_deterministic<ExPolicy>(
                part_begin, part_size, T(0));
        }
    };
}    // namespace hpx::parallel::detail
