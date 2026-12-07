//  Copyright (c) 2021-2025 Hartmut Kaiser
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

#pragma once

#include <hpx/config.hpp>
#include <hpx/serialization/config/defines.hpp>
#include <hpx/serialization/macros.hpp>
#include <hpx/serialization/traits/is_serializable.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <type_traits>
#endif

namespace hpx::traits {

    // This traits can be used in systems that assume that all types are bitwise
    // serializable by default (like SHAD), while still enforcing normal
    // serialization for a given type.

#if defined(HPX_SERIALIZATION_HAVE_ALL_TYPES_ARE_BITWISE_SERIALIZABLE)
    // By default, any abstract type or type that exposes serialization will be
    // treated as non-bitwise copyable.
    HPX_CXX_CORE_EXPORT template <typename T, typename Enable = void>
    struct is_not_bitwise_serializable
      : std::integral_constant<bool,
            std::is_abstract_v<T> || hpx::traits::has_serialize_adl_v<T>>
    {
    };

    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr bool is_not_bitwise_serializable_v =
        is_not_bitwise_serializable<T>::value;
#else
    HPX_CXX_CORE_EXPORT template <typename T, typename Enable = void>
    struct is_not_bitwise_serializable : std::true_type
    {
    };

    HPX_CXX_CORE_EXPORT template <typename T>
    inline constexpr bool is_not_bitwise_serializable_v = true;
#endif

}    // namespace hpx::traits
