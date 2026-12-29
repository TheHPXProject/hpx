//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file predicates.hpp
/// Function objects of the datapar algorithms, in addition to those in
/// hpx/execution/algorithms/detail/predicates.hpp.

#pragma once

#include <hpx/config.hpp>

#if defined(HPX_HAVE_DATAPAR)
#include <hpx/modules/execution.hpp>
#include <hpx/modules/functional.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::parallel::detail {

    // The smaller and the larger of two values or, lane by lane, of two packs.
    HPX_CXX_CORE_EXPORT struct datapar_minimum
    {
        template <typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr T operator()(
            T const& a, T const& b) const noexcept
        {
            if constexpr (std::is_arithmetic_v<T>)
                return b < a ? b : a;
            else
                return traits::choose(b < a, b, a);
        }
    };

    HPX_CXX_CORE_EXPORT struct datapar_maximum
    {
        template <typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr T operator()(
            T const& a, T const& b) const noexcept
        {
            if constexpr (std::is_arithmetic_v<T>)
                return a < b ? b : a;
            else
                return traits::choose(a < b, b, a);
        }
    };

    // The complement of a value or of each lane of a pack. Not std::bit_not<>:
    // the packs of some backends have no operator~.
    HPX_CXX_CORE_EXPORT struct datapar_complement
    {
        template <typename T>
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr T operator()(
            T const& x) const noexcept
        {
            if constexpr (std::is_arithmetic_v<T>)
                return static_cast<T>(~x);
            else if constexpr (requires { T(~x); })
                return ~x;
            else
                return x ^ T(static_cast<typename T::value_type>(-1));
        }
    };

    // Adds two elements, but can't be called with packs: an operation that is
    // known and not safe (see the specializations below), for which the kernels
    // keep the loop over the elements.
    HPX_CXX_CORE_EXPORT struct add_elements
    {
        HPX_HOST_DEVICE HPX_FORCEINLINE constexpr int operator()(
            int const a, int const b) const noexcept
        {
            return a + b;
        }
    };
}    // namespace hpx::parallel::detail

// add_elements adds, but may not be called with packs.
template <>
struct hpx::traits::binary_operation_of<hpx::parallel::detail::add_elements,
    int>
  : std::integral_constant<hpx::traits::binary_operation,
        hpx::traits::binary_operation::plus>
{
};

template <typename T>
struct hpx::traits::is_simd_safe<hpx::parallel::detail::add_elements, T>
  : std::false_type
{
};

#endif
