//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file unary_operation.hpp
/// Unary operations whose effect the algorithms know.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/thread_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <type_traits>
#endif

namespace hpx::traits {

    /// The operations unary_operation_of gives: operation::negate, bit_not,
    /// square, or none.
    HPX_CXX_CORE_EXPORT using unary_operation = operation;

    /// The operation the function object \a Op applies to a value of type
    /// \a T, the result converted to \a T (see binary_operation_of, which
    /// says the same of two values).
    ///
    /// It follows from known_operation. Specialize it for a function object
    /// that applies the operation to values of some types only, deriving from
    /// std::integral_constant<unary_operation, unary_operation::...>. A
    /// function object that converts its argument to another type first (as
    /// std::negate<U> does) counts only for its own type. Wrappers of function
    /// objects (see underlying_function) apply the operation of the function
    /// object they wrap.
    HPX_CXX_CORE_EXPORT template <typename Op, typename T,
        typename Enable = void>
    struct unary_operation_of
      : std::integral_constant<unary_operation,
            detail::known_operation_for_v<Op, T> >= operation::negate &&
                    detail::known_operation_for_v<Op, T> <= operation::square ?
                detail::known_operation_for_v<Op, T> :
                operation::none>
    {
    };

    /// The operation the function object \a Op applies to a value of type
    /// \a T (see unary_operation_of).
    HPX_CXX_CORE_EXPORT template <typename Op, typename T>
    inline constexpr unary_operation unary_operation_of_v =
        unary_operation_of<std::remove_cvref_t<Op>, T>::value;

    ///////////////////////////////////////////////////////////////////////////
    // wrappers apply the operation of the function object they wrap
    template <typename Op, typename T>
    struct unary_operation_of<Op, T,
        std::enable_if_t<has_underlying_function<Op>>>
      : unary_operation_of<underlying_function_t<Op>, T>
    {
    };
}    // namespace hpx::traits
