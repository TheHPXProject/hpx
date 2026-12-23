//  Copyright (c) 2026 TheHPXProject
//
//  SPDX-License-Identifier: BSL-1.0
//  Distributed under the Boost Software License, Version 1.0. (See accompanying
//  file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)

/// \file binary_operation.hpp
/// Binary operations whose effect the algorithms know.

#pragma once

#include <hpx/config.hpp>
#include <hpx/modules/thread_support.hpp>

#if defined(HPX_HAVE_TEXTUAL_STD_INCLUDES)
#include <functional>
#include <type_traits>
#endif

namespace hpx::traits {

    /// The operations binary_operation_of knows.
    HPX_CXX_CORE_EXPORT enum class binary_operation {
        none,           ///< not known
        plus,           ///< a + b
        minus,          ///< a - b
        multiplies,     ///< a * b
        divides,        ///< a / b
        modulus,        ///< a % b
        bit_and,        ///< a & b
        bit_or,         ///< a | b
        bit_xor,        ///< a ^ b
        logical_and,    ///< a && b
        logical_or,     ///< a || b
        minimum,        ///< the smaller of a and b
        maximum,        ///< the larger of a and b
    };

    /// The operation the function object \a Op applies to two values of type
    /// \a T. The algorithms then apply the operation themselves, for instance
    /// to packs of values in the data-parallel algorithms, or pass the
    /// corresponding operation to another library, instead of calling \a Op
    /// for each pair of elements.
    ///
    /// Specialize it for a function object type deriving from
    /// std::integral_constant<binary_operation, binary_operation::...>. A
    /// function object that converts its arguments to another type first (as
    /// std::plus<U> does) may change the result, it counts only for its own
    /// type. Wrappers of function objects (see underlying_function) apply
    /// the operation of the function object they wrap.
    ///
    /// The result is the result of the operation converted to \a T, which is
    /// how the algorithms use it (they store it as \a T, and packs of \a T
    /// compute in \a T): for unsigned char, std::minus<unsigned char> gives
    /// 0 - 1 as 255, where a - b gives the int -1; both are 255 as unsigned
    /// char. A function object whose result differs from the operation's
    /// result after that conversion must not be specialized.
    HPX_CXX_CORE_EXPORT template <typename Op, typename T,
        typename Enable = void>
    struct binary_operation_of
      : std::integral_constant<binary_operation, binary_operation::none>
    {
    };

    /// The operation the function object \a Op applies to two values of type
    /// \a T (see binary_operation_of).
    HPX_CXX_CORE_EXPORT template <typename Op, typename T>
    inline constexpr binary_operation binary_operation_of_v =
        binary_operation_of<std::remove_cvref_t<Op>, T>::value;

    ///////////////////////////////////////////////////////////////////////////
    // the operations of the standard library
#define HPX_TRAITS_BINARY_OPERATION(op)                                        \
    template <typename T>                                                      \
    struct binary_operation_of<std::op<T>, T>                                  \
      : std::integral_constant<binary_operation, binary_operation::op>         \
    {                                                                          \
    };                                                                         \
                                                                               \
    template <typename T>                                                      \
    struct binary_operation_of<std::op<>, T>                                   \
      : std::integral_constant<binary_operation, binary_operation::op>         \
    {                                                                          \
    } /**/

    HPX_TRAITS_BINARY_OPERATION(plus);
    HPX_TRAITS_BINARY_OPERATION(minus);
    HPX_TRAITS_BINARY_OPERATION(multiplies);
    HPX_TRAITS_BINARY_OPERATION(divides);
    HPX_TRAITS_BINARY_OPERATION(modulus);
    HPX_TRAITS_BINARY_OPERATION(bit_and);
    HPX_TRAITS_BINARY_OPERATION(bit_or);
    HPX_TRAITS_BINARY_OPERATION(bit_xor);
    HPX_TRAITS_BINARY_OPERATION(logical_and);
    HPX_TRAITS_BINARY_OPERATION(logical_or);

#undef HPX_TRAITS_BINARY_OPERATION

    ///////////////////////////////////////////////////////////////////////////
    // wrappers apply the operation of the function object they wrap
    template <typename Op, typename T>
    struct binary_operation_of<Op, T,
        std::enable_if_t<has_underlying_function<Op>>>
      : binary_operation_of<underlying_function_t<Op>, T>
    {
    };
}    // namespace hpx::traits
